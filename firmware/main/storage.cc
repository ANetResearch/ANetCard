// TF card over SDSPI on SPI2 (CS15 MOSI18 SCLK19 MISO20). The check mounts the
// card, writes and reads back a temporary file, then unmounts. User files are
// never touched; test files live in /sdcard/ANETCARD (the health-check file is
// deleted, the benchmark video and BENCH.CSV are kept for later runs).
#include "hw.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include <driver/sdspi_host.h>
#include <esp_check.h>
#include <esp_log.h>
#include <esp_rom_crc.h>
#include <esp_timer.h>
#include <esp_vfs_fat.h>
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
}  // namespace

esp_err_t StorageMount() {
    if (mount_users > 0) {
        ++mount_users;
        return ESP_OK;
    }
    spi_bus_config_t bus{};
    bus.mosi_io_num = YAKA_TF_MOSI_GPIO;
    bus.miso_io_num = YAKA_TF_MISO_GPIO;
    bus.sclk_io_num = YAKA_TF_SCLK_GPIO;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 4096;
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO), kTag, "SPI2");

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    host.max_freq_khz = 20000;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI2_HOST;
    slot.gpio_cs = static_cast<gpio_num_t>(YAKA_TF_CS_GPIO);
    esp_vfs_fat_sdmmc_mount_config_t mount{};
    mount.format_if_mount_failed = false;
    mount.max_files = 3;
    mount.allocation_unit_size = 16 * 1024;
    const esp_err_t result = esp_vfs_fat_sdspi_mount(kMount, &host, &slot, &mount, &mounted_card);
    if (result != ESP_OK) {
        ESP_LOGW(kTag, "mount: %s", esp_err_to_name(result));
        mounted_card = nullptr;
        spi_bus_free(SPI2_HOST);
        return result;
    }
    mount_users = 1;
    return ESP_OK;
}

void StorageUnmount() {
    if (mount_users == 0) return;
    if (--mount_users > 0) return;
    esp_vfs_fat_sdcard_unmount(kMount, mounted_card);
    mounted_card = nullptr;
    spi_bus_free(SPI2_HOST);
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
