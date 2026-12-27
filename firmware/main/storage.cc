// TF card over SDSPI on SPI2 (CS15 MOSI18 SCLK19 MISO20). The check mounts the
// card, writes and reads back a temporary file, then unmounts. User files are
// never touched; test files live in /sdcard/ANETCARD (the health-check file is
// deleted, the benchmark video and BENCH.CSV are kept for later runs).
#include "hw.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include <driver/sdspi_host.h>
#include <soc/soc_caps.h>
#if SOC_SDMMC_HOST_SUPPORTED
#include <driver/sdmmc_host.h>
#endif
#include <esp_check.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_rom_crc.h>
#include <esp_timer.h>
#include <esp_vfs_fat.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <sdmmc_cmd.h>

#include "config.h"

namespace hw {
namespace {

constexpr char kTag[] = "storage";
constexpr char kMount[] = "/sdcard";
constexpr char kDirectory[] = "/sdcard/ANETCARD";
constexpr char kFile[] = "/sdcard/ANETCARD/HCHECK.BIN";
constexpr uint32_t kTestBytes = 256 * 1024;
constexpr size_t kChunk = 4096;

void Fill(uint8_t* chunk, uint32_t offset) {
    for (size_t i = 0; i < kChunk; i += 4) {
        const uint32_t value = (offset + i) * 2654435761u;
        std::memcpy(chunk + i, &value, 4);
    }
}

esp_err_t ReadWrite(StorageReport* report, uint8_t* chunk) {
    mkdir(kDirectory, 0775);
    FILE* file = fopen(kFile, "wb");
    ESP_RETURN_ON_FALSE(file, ESP_FAIL, kTag, "create test file");
    uint32_t crc_written = 0;
    int64_t start = esp_timer_get_time();
    for (uint32_t offset = 0; offset < kTestBytes; offset += kChunk) {
        Fill(chunk, offset);
        crc_written = esp_rom_crc32_le(crc_written, chunk, kChunk);
        if (fwrite(chunk, 1, kChunk, file) != kChunk) {
            fclose(file);
            return ESP_FAIL;
        }
    }
    fflush(file);
    fsync(fileno(file));
    fclose(file);
    const int64_t write_us = esp_timer_get_time() - start;

    file = fopen(kFile, "rb");
    ESP_RETURN_ON_FALSE(file, ESP_FAIL, kTag, "open test file");
    uint32_t crc_read = 0;
    start = esp_timer_get_time();
    for (uint32_t offset = 0; offset < kTestBytes; offset += kChunk) {
        if (fread(chunk, 1, kChunk, file) != kChunk) {
            fclose(file);
            return ESP_FAIL;
        }
        crc_read = esp_rom_crc32_le(crc_read, chunk, kChunk);
    }
    fclose(file);
    const int64_t read_us = esp_timer_get_time() - start;
    unlink(kFile);

    report->test_bytes = kTestBytes;
    report->write_kbps = static_cast<uint32_t>(kTestBytes * 1000000ull / 1024 / std::max<int64_t>(write_us, 1));
    report->read_kbps = static_cast<uint32_t>(kTestBytes * 1000000ull / 1024 / std::max<int64_t>(read_us, 1));
    report->verified = crc_read == crc_written;
    return report->verified ? ESP_OK : ESP_ERR_INVALID_CRC;
}

}  // namespace

namespace {
sdmmc_card_t* mounted_card = nullptr;
int mount_users = 0;
// Voice, the recordings pages, the analysis worker and the phone portal mount
// from different tasks.
SemaphoreHandle_t mount_lock = nullptr;
portMUX_TYPE mount_lock_init = portMUX_INITIALIZER_UNLOCKED;

struct MountGuard {
    MountGuard() {
        if (!mount_lock) {
            SemaphoreHandle_t m = xSemaphoreCreateMutex();
            taskENTER_CRITICAL(&mount_lock_init);
            if (!mount_lock) {
                mount_lock = m;
                m = nullptr;
            }
            taskEXIT_CRITICAL(&mount_lock_init);
            if (m) vSemaphoreDelete(m);
        }
        xSemaphoreTake(mount_lock, portMAX_DELAY);
    }
    ~MountGuard() { xSemaphoreGive(mount_lock); }
};
std::atomic<CardState> card_state{CardState::kUnknown};
void FreeBus() {
#ifndef YAKA_TF_SDMMC
    spi_bus_free(YAKA_TF_SPI_HOST);
#endif
}
}  // namespace

esp_err_t StorageMount() {
    MountGuard guard;
    if (mount_users > 0) {
        ++mount_users;
        return ESP_OK;
    }
    esp_vfs_fat_sdmmc_mount_config_t mount{};
    mount.format_if_mount_failed = false;
    mount.max_files = 11;  // the archive (WAV, index), the reply spool (two handles) or a download, and seven for the memory when it joins its index
    mount.allocation_unit_size = 16 * 1024;
#ifdef YAKA_TF_SDMMC
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = YAKA_TF_CLK_GPIO;
    slot.cmd = YAKA_TF_CMD_GPIO;
    slot.d0 = YAKA_TF_D0_GPIO;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    const esp_err_t result = esp_vfs_fat_sdmmc_mount(kMount, &host, &slot, &mount, &mounted_card);
#else
    spi_bus_config_t bus{};
    bus.mosi_io_num = YAKA_TF_MOSI_GPIO;
    bus.miso_io_num = YAKA_TF_MISO_GPIO;
    bus.sclk_io_num = YAKA_TF_SCLK_GPIO;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 4096;
    const esp_err_t bus_result = spi_bus_initialize(YAKA_TF_SPI_HOST, &bus, SPI_DMA_CH_AUTO);
    if (bus_result != ESP_OK) {
        ESP_LOGW(kTag, "SPI2: %s", esp_err_to_name(bus_result));
        return bus_result;
    }

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = YAKA_TF_SPI_HOST;
    host.max_freq_khz = 20000;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = YAKA_TF_SPI_HOST;
    slot.gpio_cs = static_cast<gpio_num_t>(YAKA_TF_CS_GPIO);
    const esp_err_t result = esp_vfs_fat_sdspi_mount(kMount, &host, &slot, &mount, &mounted_card);
#endif
    if (result != ESP_OK) {
        ESP_LOGW(kTag, "mount: %s", esp_err_to_name(result));
        mounted_card = nullptr;
        FreeBus();
        if (result != ESP_ERR_NO_MEM) card_state = CardState::kAbsent;
        return result;
    }
    mount_users = 1;
    card_state = CardState::kPresent;
    return ESP_OK;
}

CardState StorageCardState() { return card_state.load(); }

void StorageUnmount() {
    MountGuard guard;
    if (mount_users == 0) return;
    if (--mount_users > 0) return;
    esp_vfs_fat_sdcard_unmount(kMount, mounted_card);
    mounted_card = nullptr;
    FreeBus();
}

// Console "storage probe": what is on the card when it will not mount
// (FatFs reads FAT12/16/32 on an MBR or a bare volume; not exFAT, and not a
// GUID partition map).
void StorageProbe() {
    MountGuard guard;
    if (mount_users > 0) {
        std::printf("HC storage probe mounted=1\n");
        return;
    }
#ifndef YAKA_TF_SDMMC
    spi_bus_config_t bus{};
    bus.mosi_io_num = YAKA_TF_MOSI_GPIO;
    bus.miso_io_num = YAKA_TF_MISO_GPIO;
    bus.sclk_io_num = YAKA_TF_SCLK_GPIO;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 4096;
    if (spi_bus_initialize(YAKA_TF_SPI_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = YAKA_TF_SPI_HOST;
    host.max_freq_khz = 20000;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = YAKA_TF_SPI_HOST;
    slot.gpio_cs = static_cast<gpio_num_t>(YAKA_TF_CS_GPIO);
    sdspi_dev_handle_t dev = 0;
    auto* card = static_cast<sdmmc_card_t*>(calloc(1, sizeof(sdmmc_card_t)));
    auto* sector = static_cast<uint8_t*>(heap_caps_malloc(512, MALLOC_CAP_DMA));
    if (card && sector && sdspi_host_init() == ESP_OK && sdspi_host_init_device(&slot, &dev) == ESP_OK) {
        host.slot = dev;
        if (sdmmc_card_init(&host, card) == ESP_OK && sdmmc_read_sectors(card, sector, 0, 1) == ESP_OK) {
            const bool mbr = sector[510] == 0x55 && sector[511] == 0xAA;
            char oem[9] = {};
            std::memcpy(oem, sector + 3, 8);
            for (char& c : oem) if (c && (c < 32 || c > 126)) c = '?';
            std::printf("HC storage probe sectors=%llu sig=%d oem=\"%s\" part_types=%02x,%02x,%02x,%02x first_lba=%lu\n",
                        static_cast<unsigned long long>(card->csd.capacity), mbr, oem, sector[446 + 4], sector[462 + 4],
                        sector[478 + 4], sector[494 + 4],
                        static_cast<unsigned long>(sector[454] | sector[455] << 8 | sector[456] << 16 | sector[457] << 24));
            // 0x0B/0x0C FAT32 (usable), 0x07 exFAT or NTFS, 0xEE a GUID map (not usable).
        } else {
            std::printf("HC storage probe card=none\n");
        }
        sdspi_host_remove_device(dev);
        sdspi_host_deinit();
    }
    free(card);
    heap_caps_free(sector);
    spi_bus_free(YAKA_TF_SPI_HOST);
#endif
}

esp_err_t StorageCheck(StorageReport* report) {
    std::memset(report, 0, sizeof(*report));
    esp_err_t result = StorageMount();
    if (result != ESP_OK) return result;
    sdmmc_card_t* card = mounted_card;
    std::snprintf(report->name, sizeof(report->name), "%s", card->cid.name);
    report->capacity_bytes = static_cast<uint64_t>(card->csd.capacity) * card->csd.sector_size;
    uint64_t total = 0;
    uint64_t free_bytes = 0;
    if (esp_vfs_fat_info(kMount, &total, &free_bytes) == ESP_OK) report->free_bytes = free_bytes;
    auto* chunk = static_cast<uint8_t*>(malloc(kChunk));
    result = chunk ? ReadWrite(report, chunk) : ESP_ERR_NO_MEM;
    free(chunk);
    StorageUnmount();
    return result;
}

}  // namespace hw
