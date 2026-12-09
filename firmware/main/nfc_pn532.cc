// Ported from ChatChatTech/yaka sync/hi-yaka-v3 (hi_yaka_pn532.cc, commit 0d4552f),
// Copyright (c) 2026 ChatChatTech, MIT licence. See nfc_pn532.h for the changes.
#include "nfc_pn532.h"

#include "config.h"

#include <algorithm>
#include <bitset>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <nvs.h>
#include <pn532-mifare.h>
#include <pn532-ndef.h>

#include "i18n.h"

namespace {
constexpr char kTag[] = "HiYaKaPN532";
constexpr uint32_t kNfcClockHz = YAKA_I2C_FREQUENCY_HZ;

constexpr uint16_t kNdefCommandTimeoutMs = 125;
constexpr size_t kPreviewBytes = 192;
constexpr size_t kWritableTextBytes = 48;
constexpr int kType2FirstPage = 4;
constexpr size_t kType2PageBytes = 4;
constexpr size_t kType2CcPage = 3;
constexpr uint8_t kType2Magic = 0xE1;
constexpr uint8_t kType2MaxCcSize = 0x6F;                          // At most 888 bytes.
// The emulated tag carries an ANet identity line, larger than a written tag's text.
constexpr size_t kEmulatedTextBytes = HiYaKaPn532::kMaxEmulatedText;
constexpr size_t kType4NdefFileCapacity = kEmulatedTextBytes + 9;  // NLEN + Text record.
static_assert(kType4NdefFileCapacity <= 0xFF, "the capability file states the size in one byte");

using NdefMessage =
    std::unique_ptr<pn532_ndef_message_parsed_t, decltype(&pn532_ndef_free_parsed_message)>;

pn532_uid_t MakeTarget(const HiYaKaNfcTag& tag) {
    pn532_uid_t target{};
    std::copy_n(tag.uid.begin(), tag.uid_length, target.uid);
    target.uid_length = tag.uid_length;
    target.tg = tag.target_number;
    target.sak = tag.sak;
    target.atqa = tag.atqa;
    pn532_14443_detect_card_type_and_capacity(&target, &target.blocks_count, &target.block_size);
    return target;
}

bool IsValidUid(const HiYaKaNfcTag& tag) {
    return tag.uid_length == 4 || tag.uid_length == 7 || tag.uid_length == 10;
}

const char* CardType(const pn532_uid_t& target) {
    switch (target.subtype) {
        case PN532_MIFARE_NTAG213:
            return "NTAG213";
        case PN532_MIFARE_NTAG215:
            return "NTAG215";
        case PN532_MIFARE_NTAG216:
            return "NTAG216";
        case PN532_MIFARE_CLASSIC_MINI:
            return "MIFARE Classic Mini";
        case PN532_MIFARE_CLASSIC_1K:
            return "MIFARE Classic 1K";
        case PN532_MIFARE_CLASSIC_4K:
            return "MIFARE Classic 4K";
        case PN532_MIFARE_PLUS_2K:
        case PN532_MIFARE_PLUS_4K:
            return "MIFARE Plus";
        case PN532_MIFARE_DESFIRE:
            return "ISO-DEP (Type A)";
        default:
            return "ISO 14443-A";
    }
}

// A verified GET_VERSION signature is required for writes. A Type 2 CC size
// or a manufacturer byte in the UID by itself does not identify a silicon model.
pn532_nfc_type_t ReadNtagModel(pn532_t* device, bool* needs_reselect) {
    constexpr uint8_t command = 0x60;
    std::array<uint8_t, 8> version{};
    size_t size = version.size();
    *needs_reselect = !pn532_in_communicate_thru(device, &command, 1, version.data(), &size,
                                                 kNdefCommandTimeoutMs);
    if (*needs_reselect || size != version.size() || version[0] != 0x00 || version[1] != 0x04 ||
        version[2] != 0x04 || version[3] != 0x02 || version[4] != 0x01 || version[5] != 0x00 ||
        version[7] != 0x03) {
        return PN532_MIFARE_UNKNOWN;
    }
    switch (version[6]) {
        case 0x0F:
            return PN532_MIFARE_NTAG213;
        case 0x11:
            return PN532_MIFARE_NTAG215;
        case 0x13:
            return PN532_MIFARE_NTAG216;
        default:
            return PN532_MIFARE_UNKNOWN;
    }
}

HiYaKaNdefStatus MapNdefStatus(pn532_ndef_result_t status) {
    switch (status) {
        case PN532_NDEF_OK:
            return HiYaKaNdefStatus::kOk;
        case PN532_NDEF_ERR_NO_NDEF:
            return HiYaKaNdefStatus::kEmpty;
        case PN532_NDEF_ERR_READ_ONLY:
        case PN532_NDEF_ERR_ACCESS_DENIED:
            return HiYaKaNdefStatus::kReadOnly;
        case PN532_NDEF_ERR_CARD_FULL:
            return HiYaKaNdefStatus::kTooLarge;
        case PN532_NDEF_ERR_UNSUPPORTED:
            return HiYaKaNdefStatus::kUnsupported;
        default:
            return HiYaKaNdefStatus::kIoError;
    }
}

void AppendPreviewCodepoint(std::string* output, uint32_t value) {
    if (value == '\r' || value == '\t') {
        value = ' ';
    }
    // Strip control characters and formatting controls for bidirectional text.
    if ((value < 0x20 && value != '\n') || (value >= 0x7F && value <= 0x9F) ||
        (value >= 0x202A && value <= 0x202E) || (value >= 0x2066 && value <= 0x2069)) {
        return;
    }
    if (value < 0x80) {
        output->push_back(static_cast<char>(value));
        return;
    }
    const size_t n = value < 0x800 ? 2 : (value < 0x10000 ? 3 : 4);
    if (output->size() + n > kPreviewBytes) {
        return;
    }
    constexpr std::array<uint8_t, 5> prefixes = {0, 0, 0xC0, 0xE0, 0xF0};
    std::array<char, 4> bytes{};
    for (size_t remaining = n - 1; remaining > 0; --remaining) {
        bytes[remaining] = static_cast<char>(0x80 | (value & 0x3F));
        value >>= 6;
    }
    bytes[0] = static_cast<char>(prefixes[n] | value);
    output->append(bytes.data(), n);
}

std::string Utf8Preview(std::string_view input) {
    std::string output;
    output.reserve(std::min(input.size(), kPreviewBytes));
    while (!input.empty() && output.size() + 4 <= kPreviewBytes) {
        uint8_t lead = input.front();
        input.remove_prefix(1);
        if (lead < 0x80) {
            AppendPreviewCodepoint(&output, lead);
            continue;
        }
        if (lead < 0xC2 || lead > 0xF4) {
            AppendPreviewCodepoint(&output, 0xFFFD);
            continue;
        }
        size_t n = lead < 0xE0 ? 1 : (lead < 0xF0 ? 2 : 3);
        uint32_t value = lead & (0x7F >> (n + 1));
        size_t i = 0;
        while (i < n && i < input.size() && (static_cast<uint8_t>(input[i]) & 0xC0) == 0x80) {
            value = (value << 6) | (static_cast<uint8_t>(input[i]) & 0x3F);
            ++i;
        }
        input.remove_prefix(i);
        constexpr std::array<uint32_t, 4> minimum = {0, 0x80, 0x800, 0x10000};
        const bool valid = i == n && value >= minimum[n] && value <= 0x10FFFF &&
                           (value < 0xD800 || value > 0xDFFF);
        AppendPreviewCodepoint(&output, valid ? value : 0xFFFD);
    }
    return output;
}

std::string Utf16Preview(std::string_view input) {
    std::string output;
    const bool little_endian = input.starts_with("\xFF\xFE");
    if (little_endian || input.starts_with("\xFE\xFF")) {
        input.remove_prefix(2);
    }
    const auto unit = [little_endian](std::string_view data) {
        const uint8_t first = data[0];
        const uint8_t last = data[1];
        return little_endian ? (last << 8) | first : (first << 8) | last;
    };
    while (input.size() >= 2 && output.size() + 4 <= kPreviewBytes) {
        uint32_t value = unit(input);
        input.remove_prefix(2);
        if (value >= 0xD800 && value <= 0xDBFF && input.size() >= 2) {
            const uint32_t trailing = unit(input);
            if (trailing >= 0xDC00 && trailing <= 0xDFFF) {
                value = 0x10000 + ((value - 0xD800) << 10) + (trailing - 0xDC00);
                input.remove_prefix(2);
            }
        }
        AppendPreviewCodepoint(&output, (value >= 0xD800 && value <= 0xDFFF) ? 0xFFFD : value);
    }
    if (input.size() == 1 && output.size() + 3 <= kPreviewBytes) {
        AppendPreviewCodepoint(&output, 0xFFFD);
    }
    return output;
}

std::string_view Bytes(const uint8_t* data, size_t size) {
    return size == 0 ? std::string_view{}
                     : std::string_view(reinterpret_cast<const char*>(data), size);
}

std::string HexPreview(std::string_view input) {
    constexpr size_t kHexPreviewBytes = 24;
    constexpr char kDigits[] = "0123456789ABCDEF";
    std::string output;
    for (uint8_t value : input.substr(0, kHexPreviewBytes)) {
        if (!output.empty()) {
            output += ' ';
        }
        output += kDigits[value >> 4];
        output += kDigits[value & 0x0F];
    }
    if (input.size() > kHexPreviewBytes) {
        output += " …";
    }
    return output;
}

void DescribeRecord(const pn532_ndef_record_t& record, HiYaKaNdefDetails* details) {
    const uint8_t* text = nullptr;
    size_t text_size = 0;
    bool utf16 = false;
    if (pn532_ndef_extract_text(&record, &text, &text_size, nullptr, 0, &utf16)) {
        details->content_type = T("Text", "文本");
        details->content =
            utf16 ? Utf16Preview(Bytes(text, text_size)) : Utf8Preview(Bytes(text, text_size));
        return;
    }
    if (pn532_ndef_record_is_uri(&record)) {
        std::array<char, kPreviewBytes + 1> expanded{};
        const size_t uri_size = pn532_ndef_extract_uri(&record, expanded.data(), expanded.size());
        details->content_type = "URI";
        details->content = Utf8Preview({expanded.data(), std::min(uri_size, kPreviewBytes)});
        return;
    }
    if (record.tnf == PN532_NDEF_TNF_ABSOLUTE_URI) {
        details->content_type = "URI";
        details->content = Utf8Preview(Bytes(record.type, record.type_len));
        return;
    }
    details->content_type = Utf8Preview(Bytes(record.type, std::min<uint8_t>(record.type_len, 40)));
    if (details->content_type.empty()) {
        details->content_type = "NDEF";
    }
    const auto payload = Bytes(record.payload, record.payload_len);
    details->content =
        record.tnf == PN532_NDEF_TNF_MEDIA_TYPE && details->content_type.starts_with("text/")
            ? Utf8Preview(payload)
            : HexPreview(payload);
}

void DescribeMessage(const pn532_ndef_message_parsed_t& message, HiYaKaNdefDetails* details) {
    details->record_count = static_cast<uint8_t>(std::min<size_t>(message.record_count, 255));
    if (message.record_count == 1) {
        DescribeRecord(message.records[0], details);
        return;
    }
    details->content_type = T("NDEF records", "NDEF 记录");
    std::string combined;
    constexpr size_t kMaxPreviewRecords = 4;
    const size_t preview_count = std::min(message.record_count, kMaxPreviewRecords);
    for (size_t i = 0; i < preview_count && combined.size() < kPreviewBytes; ++i) {
        HiYaKaNdefDetails record;
        DescribeRecord(message.records[i], &record);
        if (i != 0) {
            combined += '\n';
        }
        combined += record.content_type + "  " + record.content;
    }
    details->content = Utf8Preview(combined);
}

using TextPayload = std::array<uint8_t, kWritableTextBytes + 3>;
using EmulatedPayload = std::array<uint8_t, kEmulatedTextBytes + 3>;

template <size_t N>
bool BuildText(std::string_view text, pn532_ndef_record_t* record, std::array<uint8_t, N>* payload) {
    return !text.empty() && text.size() + 3 <= N && Utf8Preview(text) == text &&
           pn532_ndef_make_text_record(record, "en", reinterpret_cast<const uint8_t*>(text.data()),
                                       text.size(), false, payload->data(), payload->size());
}

// Recognize the factory-formatted empty layout and allow the component to
// preserve its leading control TLV. Refuse arbitrary or malformed layouts.
bool HasEmptyNdef(std::string_view data) {
    constexpr std::string_view empty_ndef("\x03\x00\xFE", 3);
    if (data.size() >= 5 && (data[0] == 1 || data[0] == 2) && data[1] == 3) {
        data.remove_prefix(5);
    }
    return data.starts_with(empty_ndef);
}

int DynamicLockPage(pn532_nfc_type_t subtype) {
    switch (subtype) {
        case PN532_MIFARE_NTAG213:
            return 0x28;
        case PN532_MIFARE_NTAG215:
            return 0x82;
        case PN532_MIFARE_NTAG216:
            return 0xE2;
        default:
            return 0;
    }
}

constexpr int kClassicBlockBytes = 16;
constexpr int kClassicDataBlocks = 3;
constexpr int kClassicSectorCount = 16;
constexpr uint8_t kClassicAuthRefused = 0x14;  // UM0701 Table 13.
constexpr std::array<uint8_t, 6> kPublicMadKey = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5};
constexpr std::array<uint8_t, 6> kPublicNdefKey = {0xD3, 0xF7, 0xD3, 0xF7, 0xD3, 0xF7};
using ClassicBlock = std::array<uint8_t, kClassicBlockBytes>;
using ClassicMad = std::array<uint8_t, 2 * kClassicBlockBytes>;
using ClassicKey = std::array<uint8_t, 6>;
constexpr ClassicKey kClassicFactoryKey{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
constexpr ClassicBlock kClassicFactoryTrailer{
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x07, 0x80, 0x69,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

struct ClassicNdefArea {
    int first_sector = 0;
    int sector_count = 0;
};

uint8_t ClassicMadCrc(const ClassicMad& mad) {
    // AN10787 §3.7 preload E3h in the MIFARE CRC hardware. The equivalent
    // MSB-first software implementation uses its bit-reversal C7h.
    uint8_t crc = 0xC7;
    for (size_t i = 1; i < mad.size(); ++i) {
        crc ^= mad[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = static_cast<uint8_t>((crc << 1) ^ ((crc & 0x80) ? 0x1D : 0));
        }
    }
    return crc;
}

bool AuthenticateClassic(pn532_t* device, const pn532_uid_t& target, int block,
                         const ClassicKey& key, uint8_t command = PN532_MIFARE_CMD_AUTH_A) {
    // A failed authentication can drop the target. Select afresh, and reject a
    // replacement card or any field with more than one target before addressing it.
    const std::unique_ptr<pn532_uids_array_t, decltype(&std::free)> cards(
        pn532_14443_get_all_uids_ex(device, nullptr), std::free);
    if (!cards || cards->uids_count != 1) {
        return false;
    }
    const auto& present = cards->uids[0];
    return present.uid_length == target.uid_length && present.sak == target.sak &&
           present.atqa == target.atqa &&
           std::equal(target.uid, target.uid + target.uid_length, present.uid) &&
           pn532_14443_select_by_uid(device, &present) &&
           pn532_14443_authenticate(device, key.data(), command, &present, block);
}

bool IsFactoryClassicSector(pn532_t* device, const pn532_uid_t& target, int sector) {
    const int base = sector * (kClassicDataBlocks + 1);
    const int first = base + (sector == 0 ? 1 : 0);
    const int trailer = base + kClassicDataBlocks;
    ClassicBlock data{};
    // With factory permissions, authentication with Key A allows reading the
    // access bytes, GPB and factory Key B. The manufacturer block is immutable here.
    if (!AuthenticateClassic(device, target, first, kClassicFactoryKey) ||
        !pn532_14443_block_read(device, trailer, data.data(), data.size()) ||
        !std::equal(kClassicFactoryTrailer.begin() + 6, kClassicFactoryTrailer.end(),
                    data.begin() + 6)) {
        return false;
    }
    for (int block = first; block < trailer; ++block) {
        if (!pn532_14443_block_read(device, block, data.data(), data.size()) ||
            data != ClassicBlock{}) {
            return false;
        }
    }
    return true;
}

bool IsFactoryClassic(pn532_t* device, const pn532_uid_t& target) {
    for (int sector = 0; sector < kClassicSectorCount; ++sector) {
        if (!IsFactoryClassicSector(device, target, sector)) {
            return false;
        }
    }
    return true;
}

bool LoadClassicAdministrationKey(ClassicKey* key) {
    nvs_handle_t handle;
    if (nvs_open("hi_yaka_nfc", NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    size_t size = key->size();
    esp_err_t status = nvs_get_blob(handle, "classic_key_b", key->data(), &size);
    const auto usable = [&] {
        return *key != ClassicKey{} && *key != kClassicFactoryKey &&
               *key != kPublicMadKey && *key != kPublicNdefKey;
    };
    if (status == ESP_ERR_NVS_NOT_FOUND) {
        do {
            esp_fill_random(key->data(), key->size());
        } while (!usable());
        status = nvs_set_blob(handle, "classic_key_b", key->data(), key->size());
        if (status == ESP_OK) {
            status = nvs_commit(handle);
        }
    }
    nvs_close(handle);
    return status == ESP_OK && size == key->size() && usable();
}

ClassicBlock MakeClassicTrailer(const ClassicKey& key_a, const std::array<uint8_t, 4>& access,
                                const ClassicKey& key_b) {
    ClassicBlock trailer{};
    std::copy(key_a.begin(), key_a.end(), trailer.begin());
    std::copy(access.begin(), access.end(), trailer.begin() + 6);
    std::copy(key_b.begin(), key_b.end(), trailer.begin() + 10);
    return trailer;
}

HiYaKaNdefStatus FindClassicNdefArea(pn532_t* device, const pn532_uid_t& target,
                                     ClassicNdefArea* area) {
    // The ordinary NDEF reader uses standard MAD1 public access.
    if (!pn532_14443_authenticate(device, kPublicMadKey.data(), PN532_MIFARE_CMD_AUTH_A, &target,
                                  1)) {
        ESP_LOGI(kTag, "NFC Classic MAD unavailable: target_status=0x%02X",
                 device->last_target_status);
        return device->last_target_status == kClassicAuthRefused ? HiYaKaNdefStatus::kUnformatted
                                                                 : HiYaKaNdefStatus::kIoError;
    }
    ClassicBlock trailer{};
    ClassicMad mad{};
    if (!pn532_14443_block_read(device, 3, trailer.data(), trailer.size()) ||
        !pn532_14443_block_read(device, 1, mad.data(), kClassicBlockBytes) ||
        !pn532_14443_block_read(device, 2, mad.data() + kClassicBlockBytes, kClassicBlockBytes)) {
        return HiYaKaNdefStatus::kIoError;
    }
    if ((trailer[9] & 0x83) != 0x81 || ClassicMadCrc(mad) != mad[0]) {
        return HiYaKaNdefStatus::kUnformatted;
    }
    for (int sector = 1; sector < kClassicSectorCount; ++sector) {
        // NFC AID 03E1h, least-significant byte first in the directory.
        if (mad[2 * sector] != 0xE1 || mad[2 * sector + 1] != 0x03) {
            continue;
        }
        if (area->sector_count == 0) {
            area->first_sector = sector;
        }
        if (sector != area->first_sector + area->sector_count) {
            return HiYaKaNdefStatus::kUnsupported;
        }
        ++area->sector_count;
    }
    return area->sector_count > 0 ? HiYaKaNdefStatus::kOk : HiYaKaNdefStatus::kUnformatted;
}

HiYaKaNdefStatus OpenClassicNdefSector(pn532_t* device, const pn532_uid_t& target, int first_block,
                                       ClassicBlock* trailer) {
    if (!pn532_14443_authenticate(device, kPublicNdefKey.data(), PN532_MIFARE_CMD_AUTH_A, &target,
                                  first_block)) {
        return device->last_target_status == kClassicAuthRefused ? HiYaKaNdefStatus::kReadOnly
                                                                 : HiYaKaNdefStatus::kIoError;
    }
    if (!pn532_14443_block_read(device, first_block + kClassicDataBlocks, trailer->data(),
                                trailer->size())) {
        return HiYaKaNdefStatus::kIoError;
    }
    if (((*trailer)[9] >> 6) != 1) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    return ((*trailer)[9] & 0x0C) == 0 ? HiYaKaNdefStatus::kOk : HiYaKaNdefStatus::kReadOnly;
}

HiYaKaNdefStatus ParseNdefBytes(std::string_view bytes, HiYaKaNdefDetails* details) {
    pn532_ndef_message_parsed_t* raw = nullptr;
    const auto status = pn532_ndef_parse_message(reinterpret_cast<const uint8_t*>(bytes.data()),
                                                 bytes.size(), &raw);
    const NdefMessage message(raw, pn532_ndef_free_parsed_message);
    if (status != PN532_NDEF_OK || !message) {
        return MapNdefStatus(status == PN532_NDEF_OK ? PN532_NDEF_ERR_PARSE_FAILED : status);
    }
    DescribeMessage(*message, details);
    return HiYaKaNdefStatus::kOk;
}

HiYaKaNdefStatus ReadClassicNdef(pn532_t* device, const pn532_uid_t& target,
                                 HiYaKaNdefDetails* details) {
    ClassicNdefArea area;
    if (const auto status = FindClassicNdefArea(device, target, &area);
        status != HiYaKaNdefStatus::kOk) {
        return status;
    }

    // Only data bytes from the contiguous public NFC sectors. Accumulate
    // complete blocks so a TLV split between sectors is parsed correctly.
    std::array<uint8_t, (kClassicSectorCount - 1) * kClassicDataBlocks * kClassicBlockBytes>
        memory{};
    size_t used = 0;
    size_t tlv = 0;
    for (int sector = area.first_sector; sector < area.first_sector + area.sector_count; ++sector) {
        const int first_block = sector * (kClassicDataBlocks + 1);
        ClassicBlock trailer{};
        if (const auto status = OpenClassicNdefSector(device, target, first_block, &trailer);
            status != HiYaKaNdefStatus::kOk) {
            return status;
        }
        for (int block = 0; block < kClassicDataBlocks; ++block) {
            if (!pn532_14443_block_read(device, first_block + block, memory.data() + used,
                                        kClassicBlockBytes)) {
                return HiYaKaNdefStatus::kIoError;
            }
            used += kClassicBlockBytes;
            while (tlv < used) {
                const uint8_t type = memory[tlv];
                if (type == 0x00) {
                    ++tlv;
                    continue;
                }
                if (type == 0xFE) {
                    return HiYaKaNdefStatus::kEmpty;
                }
                if (tlv + 2 > used) {
                    break;
                }
                size_t header = 2;
                size_t length = memory[tlv + 1];
                if (length == 0xFF) {
                    if (tlv + 4 > used) {
                        break;
                    }
                    header = 4;
                    length = (memory[tlv + 2] << 8) | memory[tlv + 3];
                }
                if (tlv + header + length > used) {
                    break;
                }
                if (type == 0x03) {
                    return length == 0 ? HiYaKaNdefStatus::kEmpty
                                       : ParseNdefBytes(Bytes(memory.data() + tlv + header, length),
                                                        details);
                }
                tlv += header + length;
            }
        }
    }
    return tlv == used ? HiYaKaNdefStatus::kEmpty : HiYaKaNdefStatus::kTooLarge;
}

HiYaKaNdefStatus WriteClassicNdef(pn532_t* device, const pn532_uid_t& target,
                                  const pn532_ndef_message_t& message) {
    ClassicNdefArea area;
    if (const auto status = FindClassicNdefArea(device, target, &area);
        status != HiYaKaNdefStatus::kOk) {
        return status;
    }
    // A single public data block is sufficient for the product's HiYaKa demo.
    // Never modify a directory, a sector trailer or adjacent application data.
    const int first_block = area.first_sector * (kClassicDataBlocks + 1);
    ClassicBlock trailer{};
    if (const auto status = OpenClassicNdefSector(device, target, first_block, &trailer);
        status != HiYaKaNdefStatus::kOk) {
        return status;
    }
    // AN1305 Table 5/Table 12 and MF1S50YYX_V1 Figure 10. The two supported
    // write layouts grant public Key A write on a 000b data block.
    constexpr std::array<uint8_t, 3> kSectorReadWrite = {0x7F, 0x07, 0x88};
    constexpr std::array<uint8_t, 3> kSectorBlockedReadWrite = {0x77, 0x8F, 0x08};
    if ((trailer[9] & 0x03) != 0 ||
        (!std::equal(kSectorReadWrite.begin(), kSectorReadWrite.end(), trailer.begin() + 6) &&
         !std::equal(kSectorBlockedReadWrite.begin(), kSectorBlockedReadWrite.end(),
                     trailer.begin() + 6))) {
        return HiYaKaNdefStatus::kReadOnly;
    }
    ClassicBlock new_block{};
    if (!pn532_14443_block_read(device, first_block, new_block.data(), new_block.size())) {
        return HiYaKaNdefStatus::kIoError;
    }
    constexpr std::array<uint8_t, 3> kEmptyTlv = {0x03, 0x00, 0xFE};
    if (!std::equal(kEmptyTlv.begin(), kEmptyTlv.end(), new_block.begin()) ||
        !std::all_of(new_block.begin() + kEmptyTlv.size(), new_block.end(),
                     [](uint8_t b) { return b == 0; })) {
        return HiYaKaNdefStatus::kOccupied;
    }
    const size_t size =
        pn532_ndef_encode_message(&message, new_block.data() + 2, new_block.size() - 3);
    if (size == 0) {
        return HiYaKaNdefStatus::kTooLarge;
    }
    new_block[1] = static_cast<uint8_t>(size);
    new_block[2 + size] = 0xFE;
    ClassicBlock verify{};
    return pn532_14443_block_write(device, first_block, new_block.data(), new_block.size()) == 0 &&
                   pn532_14443_block_read(device, first_block, verify.data(), verify.size()) &&
                   verify == new_block
               ? HiYaKaNdefStatus::kOk
               : HiYaKaNdefStatus::kIoError;
}

// NFC Forum Type 4 mapping version 2.0. The reader may only select and read
// the capability container and the synthetic NDEF file.
constexpr uint16_t kCapabilityFileId = 0xE103;
constexpr uint16_t kNdefFileId = 0xE104;
constexpr uint8_t kType4MaxRead = 64;
constexpr std::array<uint8_t, 15> kCapabilityFile = {
    0x00, 0x0F, 0x20, 0x00, kType4MaxRead,          0x00, 0x3B, 0x04,
    0x06, 0xE1, 0x04, 0x00, kType4NdefFileCapacity, 0x00, 0xFF,
};
constexpr std::array<uint8_t, 7> kNdefAid = {0xD2, 0x76, 0x00, 0x00, 0x85, 0x01, 0x01};

using Type4File = std::array<uint8_t, kType4NdefFileCapacity>;
using Type4Response = std::array<uint8_t, kType4MaxRead + 2>;

HiYaKaNdefStatus ExchangeType4(pn532_t* device, const uint8_t* command, size_t command_size,
                               uint8_t* data, size_t expected_size) {
    Type4Response response{};
    size_t size = response.size();
    if (!pn532_14443_4_transceive(device, command, command_size, response.data(), &size) ||
        size < 2) {
        return HiYaKaNdefStatus::kIoError;
    }
    const uint16_t sw = (response[size - 2] << 8) | response[size - 1];
    if (sw == 0x6A82) {
        return HiYaKaNdefStatus::kUnformatted;
    }
    if (sw == 0x6982 || sw == 0x6985) {
        return HiYaKaNdefStatus::kReadOnly;
    }
    if (sw != 0x9000 || (expected_size > 0 && size != expected_size + 2)) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    if (expected_size > 0) {
        std::copy_n(response.begin(), expected_size, data);
    }
    return HiYaKaNdefStatus::kOk;
}

HiYaKaNdefStatus ReadType4Binary(pn532_t* device, uint16_t offset, uint8_t* data, size_t size) {
    const std::array<uint8_t, 5> command = {0x00, 0xB0, static_cast<uint8_t>(offset >> 8),
                                            static_cast<uint8_t>(offset),
                                            static_cast<uint8_t>(size)};
    return ExchangeType4(device, command.data(), command.size(), data, size);
}

HiYaKaNdefStatus ReadType4Ndef(pn532_t* device, HiYaKaNdefDetails* details) {
    std::array<uint8_t, 13> select_app{0x00, 0xA4, 0x04, 0x00, kNdefAid.size()};
    std::copy(kNdefAid.begin(), kNdefAid.end(), select_app.begin() + 5);
    if (const auto status = ExchangeType4(device, select_app.data(), select_app.size(), nullptr, 0);
        status != HiYaKaNdefStatus::kOk) {
        return status;
    }
    std::array<uint8_t, 7> select_file = {0x00, 0xA4, 0x00, 0x0C, 2, 0xE1, 0x03};
    if (const auto status =
            ExchangeType4(device, select_file.data(), select_file.size(), nullptr, 0);
        status != HiYaKaNdefStatus::kOk) {
        return status;
    }
    std::array<uint8_t, 15> cc{};
    if (const auto status = ReadType4Binary(device, 0, cc.data(), cc.size());
        status != HiYaKaNdefStatus::kOk) {
        return status;
    }
    const size_t mle = (cc[3] << 8) | cc[4];
    const int cc_len = (cc[0] << 8) | cc[1];
    const int file_capacity = (cc[11] << 8) | cc[12];
    // Standard NDEF File Control TLV, no extended addressing or non-NDEF apps.
    if (cc_len < 15 || (cc[2] >> 4) != 2 || mle < 15 || cc[7] != 0x04 || cc[8] != 0x06 ||
        file_capacity <= 2) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    if (cc[13] != 0x00) {
        return HiYaKaNdefStatus::kReadOnly;
    }
    select_file[5] = cc[9];
    select_file[6] = cc[10];
    if (const auto status =
            ExchangeType4(device, select_file.data(), select_file.size(), nullptr, 0);
        status != HiYaKaNdefStatus::kOk) {
        return status;
    }
    std::array<uint8_t, 2> nlen{};
    if (const auto status = ReadType4Binary(device, 0, nlen.data(), nlen.size());
        status != HiYaKaNdefStatus::kOk) {
        return status;
    }
    const size_t total = (nlen[0] << 8) | nlen[1];
    if (total == 0) {
        return HiYaKaNdefStatus::kEmpty;
    }
    constexpr size_t kMaxNdefReadBytes = 888;
    if (total > kMaxNdefReadBytes || total > static_cast<size_t>(file_capacity - 2)) {
        return HiYaKaNdefStatus::kTooLarge;
    }
    std::array<uint8_t, kMaxNdefReadBytes> message{};
    size_t offset = 0;
    while (offset < total) {
        const size_t chunk =
            std::min({total - offset, mle - 2, static_cast<size_t>(kType4MaxRead)});
        if (const auto status = ReadType4Binary(device, offset + 2, message.data() + offset, chunk);
            status != HiYaKaNdefStatus::kOk) {
            return status;
        }
        offset += chunk;
    }
    return ParseNdefBytes(Bytes(message.data(), total), details);
}

struct Type4Selection {
    bool application = false;
    uint16_t file_id = 0;
};

struct Type4Reply {
    const uint8_t* data = nullptr;
    size_t size = 0;
    uint16_t status = 0x9000;
};

Type4Reply HandleType4Command(const pn532_apdu_command_t& apdu, const Type4File& file,
                              Type4Selection* selection) {
    if (apdu.cla != 0) {
        return {.status = 0x6E00};
    }
    if (apdu.ins == 0xA4) {
        if (apdu.p1 == 0x04 && apdu.p2 == 0 && apdu.data_len == kNdefAid.size() &&
            std::equal(kNdefAid.begin(), kNdefAid.end(), apdu.data)) {
            *selection = {.application = true};
            return {};
        }
        if (apdu.p1 != 0 || (apdu.p2 != 0 && apdu.p2 != 0x0C) || apdu.data_len != 2 ||
            !selection->application) {
            return {.status = 0x6A82};
        }
        const uint16_t id = (apdu.data[0] << 8) | apdu.data[1];
        if (id != kCapabilityFileId && id != kNdefFileId) {
            return {.status = 0x6A82};
        }
        selection->file_id = id;
        return {};
    }
    if (apdu.ins == 0xD6) {
        return {.status = 0x6982};  // UPDATE BINARY is never allowed.
    }
    if (apdu.ins != 0xB0) {
        return {.status = 0x6D00};
    }
    if (selection->file_id == 0) {
        return {.status = 0x6986};
    }
    if ((apdu.p1 & 0x80) != 0 || apdu.data_len != 0 || !apdu.has_le || apdu.le > kType4MaxRead) {
        return {.status = 0x6700};
    }
    const size_t offset = (apdu.p1 << 8) | apdu.p2;
    const bool capability = selection->file_id == kCapabilityFileId;
    const size_t file_size = capability ? kCapabilityFile.size() : file.size();
    if (offset >= file_size) {
        return {.status = 0x6B00};
    }
    const auto* data = capability ? kCapabilityFile.data() : file.data();
    return {data + offset, std::min<size_t>(apdu.le, file_size - offset),
            static_cast<uint16_t>(offset + apdu.le <= file_size ? 0x9000 : 0x6282)};
}

HiYaKaNfcEmulationResult RunType4Target(pn532_t* device, const Type4File& file, size_t ndef_size,
                                        const std::atomic_bool& cancelled, int64_t deadline_us) {
    constexpr uint8_t kSetParameters = 0x12;
    constexpr uint8_t kTgInitAsTarget = 0x8C;
    constexpr uint8_t kTgGetData = 0x86;
    constexpr uint8_t kTgSetData = 0x8E;
    // Preserve automatic ATR and RATS, enable ISO/IEC 14443-4 PICC (UM0701 §7.2.9).
    constexpr uint8_t kPiccParameters = 0x34;
    size_t received = 0;
    if (!pn532_execute_command(device, kSetParameters, &kPiccParameters, 1, nullptr, &received,
                               kNdefCommandTimeoutMs) ||
        received != 0) {
        ESP_LOGW(kTag, "NFC target setup failed: cmd_state=%u", device->last_command_status);
        return HiYaKaNfcEmulationResult::kIoError;
    }

    // UM0701 §7.3.14: passive PICC-only, SENS_RES 04 00, NFCID1t (PN532
    // prepends 08), SEL_RES 20. FeliCa/NFCID3t and optional fields stay zero.
    std::array<uint8_t, 37> target{};
    target[0] = 0x05;
    target[1] = 0x04;
    const uint32_t local_id = esp_random();
    target[3] = static_cast<uint8_t>(local_id >> 16);
    target[4] = static_cast<uint8_t>(local_id >> 8);
    target[5] = static_cast<uint8_t>(local_id);
    target[6] = 0x20;

    std::array<uint8_t, PN532_MAX_BUF_SIZE> request{};
    bool activated = false;
    unsigned activation_windows = 0;
    while (!cancelled.load() && esp_timer_get_time() < deadline_us) {
        // On timeout the component sends the UM0701 §6.2.2 abort ACK.
        // Slice the activation wait so cancel can run with no external field.
        const int64_t start_us = esp_timer_get_time();
        const uint16_t wait_ms = std::clamp<int64_t>((deadline_us - start_us) / 1000, 1, 2500);
        ++activation_windows;
        received = request.size();
        if (pn532_execute_command(device, kTgInitAsTarget, target.data(), target.size(),
                                  request.data(), &received, wait_ms)) {
            ESP_LOGI(kTag, "NFC target activation: mode=0x%02X frame_bytes=%u attempt=%u",
                     request[0], static_cast<unsigned>(received), activation_windows);
            if (received < 3 || (request[0] & 0x7F) != 0x08 || request[1] != 0xE0) {
                return HiYaKaNfcEmulationResult::kIoError;
            }
            activated = true;
            break;
        }
        if (esp_timer_get_time() - start_us < wait_ms * 1000) {
            ESP_LOGW(kTag, "NFC target activation failed early: cmd_state=%u attempt=%u",
                     device->last_command_status, activation_windows);
            return HiYaKaNfcEmulationResult::kIoError;
        }
    }
    if (!activated) {
        ESP_LOGI(kTag, "NFC target not activated: windows=%u cancelled=%d", activation_windows,
                 cancelled.load());
    }

    Type4Selection selection;
    std::bitset<kType4NdefFileCapacity> covered;
    size_t sent_ndef_bytes = 0;
    unsigned apdus = 0;
    while (activated && !cancelled.load() && esp_timer_get_time() < deadline_us) {
        received = request.size();
        if (!pn532_execute_command(device, kTgGetData, nullptr, 0, request.data(), &received,
                                   250)) {
            ESP_LOGI(kTag, "NFC target wait APDU ended: cmd_state=%u apdus=%u",
                     device->last_command_status, apdus);
            break;
        }
        if (received == 1 && request[0] == 0x29) {  // Target released by reader.
            ESP_LOGI(kTag, "NFC target released: apdus=%u", apdus);
            break;
        }
        if (received <= 1 || request[0] != 0) {  // Includes unsupported chained requests.
            ESP_LOGW(kTag, "NFC target get data failed: status=0x%02X frame_bytes=%u", request[0],
                     static_cast<unsigned>(received));
            return HiYaKaNfcEmulationResult::kIoError;
        }
        pn532_apdu_command_t apdu{};
        const auto reply =
            pn532_apdu_parse_command(request.data() + 1, received - 1, &apdu) == ESP_OK
                ? HandleType4Command(apdu, file, &selection)
                : Type4Reply{.status = 0x6700};
        if (++apdus <= 12 || reply.status != 0x9000) {
            ESP_LOGI(kTag, "NFC target APDU #%u: ins=0x%02X file=0x%04X sw=0x%04X send_bytes=%u",
                     apdus, apdu.ins, selection.file_id, reply.status,
                     static_cast<unsigned>(reply.size));
        }
        Type4Response response{};
        size_t response_size = 0;
        if (pn532_apdu_build_response(response.data(), response.size(), reply.data, reply.size,
                                      reply.status >> 8, reply.status & 0xFF,
                                      &response_size) != ESP_OK) {
            return HiYaKaNfcEmulationResult::kIoError;
        }
        received = request.size();
        if (!pn532_execute_command(device, kTgSetData, response.data(), response_size,
                                   request.data(), &received, kNdefCommandTimeoutMs) ||
            received != 1 || request[0] != 0) {
            ESP_LOGW(kTag, "NFC target set data failed: cmd_state=%u apdus=%u",
                     device->last_command_status, apdus);
            return HiYaKaNfcEmulationResult::kIoError;
        }
        if (selection.file_id == kNdefFileId && apdu.ins == 0xB0 && reply.size > 0) {
            const size_t offset = reply.data - file.data();
            for (size_t i = offset; i < std::min(offset + reply.size, ndef_size); ++i) {
                if (!covered.test(i)) {
                    covered.set(i);
                    ++sent_ndef_bytes;
                }
            }
            if (sent_ndef_bytes == ndef_size) {
                return HiYaKaNfcEmulationResult::kRead;
            }
        }
    }
    return cancelled.load() ? HiYaKaNfcEmulationResult::kCancelled
                            : HiYaKaNfcEmulationResult::kTimeout;
}
}

HiYaKaPn532::HiYaKaPn532(i2c_master_bus_handle_t bus) : bus_handle_(bus) {}

HiYaKaPn532::~HiYaKaPn532() {
    if (device_ != nullptr) {
        pn532_deinit(device_, true);
    } else if (bus_ != nullptr) {
        pn532_bus_destroy(bus_);
    }
}

esp_err_t HiYaKaPn532::Initialize() {
    std::lock_guard lock(command_mutex_);
    if (bus_handle_ == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (device_ != nullptr) {
        return ESP_OK;
    }

    // The PN532 shares I2C0 with the codecs, expander and IMU. IRQ and
    // RES&OFF are not routed to the MCU, so this board must use bounded polling.
    bus_ = pn532_i2c_attach(YAKA_I2C_PORT, YAKA_PN532_I2C_ADDRESS, kNfcClockHz);
    if (bus_ == nullptr) {
        return ESP_FAIL;
    }
    device_ = pn532_init(bus_, GPIO_NUM_NC, GPIO_NUM_NC);
    if (device_ == nullptr) {
        pn532_bus_destroy(bus_);
        bus_ = nullptr;
        return ESP_ERR_NOT_FOUND;
    }

    firmware_version_ = pn532_get_firmware_version(device_);
    if (firmware_version_ == 0 || (firmware_version_ >> 24) != 0x32) {
        pn532_deinit(device_, true);
        device_ = nullptr;
        bus_ = nullptr;
        return ESP_ERR_INVALID_RESPONSE;
    }
    ESP_LOGI(kTag, "ready: IC=0x%02lX version=%lu.%lu support=0x%02lX polling-only scl_hz=%lu",
             static_cast<unsigned long>((firmware_version_ >> 24) & 0xFF),
             static_cast<unsigned long>((firmware_version_ >> 16) & 0xFF),
             static_cast<unsigned long>((firmware_version_ >> 8) & 0xFF),
             static_cast<unsigned long>(firmware_version_ & 0xFF),
             static_cast<unsigned long>(kNfcClockHz));
    return ESP_OK;
}

HiYaKaNfcPollResult HiYaKaPn532::PollIso14443A(HiYaKaNfcTag* tag,
                                                uint16_t timeout_ms) {
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr || tag == nullptr || timeout_ms == 0) {
        return HiYaKaNfcPollResult::kInvalidState;
    }
    *tag = {};
    device_->timeout_ms = timeout_ms;
    pn532_poll_status_t status = PN532_POLL_INVALID_ARGUMENT;
    pn532_uids_array_t* targets = pn532_14443_get_all_uids_ex(device_, &status);
    if (targets != nullptr && status == PN532_POLL_FOUND && targets->uids_count > 0) {
        const pn532_uid_t& first = targets->uids[0];
        tag->target_count = targets->uids_count;
        tag->uid_length = static_cast<uint8_t>(
            std::clamp<int>(first.uid_length, 0, static_cast<int>(tag->uid.size())));
        std::copy_n(first.uid, tag->uid_length, tag->uid.begin());
        tag->sak = first.sak;
        tag->atqa = first.atqa;
        tag->target_number = first.tg;
        std::free(targets);
        return HiYaKaNfcPollResult::kFound;
    }
    std::free(targets);
    switch (status) {
        case PN532_POLL_NO_TARGET:
            return HiYaKaNfcPollResult::kNoTarget;
        case PN532_POLL_TIMEOUT:
            return HiYaKaNfcPollResult::kTimeout;
        case PN532_POLL_TRANSPORT_ERROR:
            return HiYaKaNfcPollResult::kTransportError;
        case PN532_POLL_PROTOCOL_ERROR:
            return HiYaKaNfcPollResult::kProtocolError;
        case PN532_POLL_NO_MEMORY:
            return HiYaKaNfcPollResult::kNoMemory;
        case PN532_POLL_INVALID_ARGUMENT:
            return HiYaKaNfcPollResult::kInvalidState;
        case PN532_POLL_FOUND:
            return HiYaKaNfcPollResult::kProtocolError;
    }
    return HiYaKaNfcPollResult::kProtocolError;
}

std::string HiYaKaPn532::DescribeTag(const HiYaKaNfcTag& tag) {
    return IsValidUid(tag) ? CardType(MakeTarget(tag)) : "";
}

HiYaKaNdefStatus HiYaKaPn532::ReadNdef(const HiYaKaNfcTag& tag, HiYaKaNdefDetails* details) {
    if (details == nullptr || !IsValidUid(tag)) {
        return HiYaKaNdefStatus::kIoError;
    }
    *details = {};
    auto target = MakeTarget(tag);
    details->card_type = CardType(target);
    const bool classic_1k = tag.sak == 0x08 && target.subtype == PN532_MIFARE_CLASSIC_1K;
    const bool iso_dep = target.subtype == PN532_MIFARE_DESFIRE;
    if (!classic_1k && !iso_dep && target.subtype != PN532_MIFARE_ULTRALIGHT) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return HiYaKaNdefStatus::kIoError;
    }
    device_->timeout_ms = kNdefCommandTimeoutMs;
    if (!pn532_14443_select_by_uid(device_, &target)) {
        return HiYaKaNdefStatus::kIoError;
    }
    if (classic_1k) {
        return ReadClassicNdef(device_, target, details);
    }
    if (iso_dep) {
        return ReadType4Ndef(device_, details);
    }
    bool needs_reselect = false;
    if (tag.uid_length == 7 && tag.uid[0] == 0x04) {
        const auto model = ReadNtagModel(device_, &needs_reselect);
        if (model != PN532_MIFARE_UNKNOWN) {
            target.subtype = model;
            details->card_type = CardType(target);
        }
    }
    if (needs_reselect && !pn532_14443_select_by_uid(device_, &target)) {
        return HiYaKaNdefStatus::kIoError;
    }
    std::array<uint8_t, 16> cc{};
    if (!pn532_14443_block_read(device_, kType2CcPage, cc.data(), cc.size())) {
        return HiYaKaNdefStatus::kIoError;
    }
    if (cc[0] != kType2Magic) {
        return target.subtype == PN532_MIFARE_ULTRALIGHT ? HiYaKaNdefStatus::kUnsupported
                                                         : HiYaKaNdefStatus::kUnformatted;
    }
    if (target.subtype == PN532_MIFARE_ULTRALIGHT) {
        details->card_type = "NFC Type 2";
    }
    if (cc[2] > kType2MaxCcSize) {
        return HiYaKaNdefStatus::kTooLarge;
    }

    pn532_ndef_message_parsed_t* raw = nullptr;
    const auto status = pn532_ndef_read_card_auto(device_, &target, &raw);
    const NdefMessage message(raw, pn532_ndef_free_parsed_message);
    if (status != PN532_NDEF_OK) {
        return MapNdefStatus(status);
    }
    if (!message || message->record_count == 0) {
        return HiYaKaNdefStatus::kEmpty;
    }
    DescribeMessage(*message, details);
    return HiYaKaNdefStatus::kOk;
}

HiYaKaNdefStatus HiYaKaPn532::WriteNdefText(const HiYaKaNfcTag& tag, std::string_view text) {
    if (!IsValidUid(tag) || tag.target_count != 1) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    auto target = MakeTarget(tag);
    const bool classic_1k = tag.sak == 0x08 && target.subtype == PN532_MIFARE_CLASSIC_1K;
    const bool ntag_candidate = tag.uid_length == 7 && tag.uid[0] == 0x04 && tag.sak == 0x00;
    if (!classic_1k && !ntag_candidate) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    pn532_ndef_record_t record{};
    TextPayload payload{};
    if (!BuildText(text, &record, &payload)) {
        return text.size() > kWritableTextBytes ? HiYaKaNdefStatus::kTooLarge
                                                : HiYaKaNdefStatus::kUnsupported;
    }
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return HiYaKaNdefStatus::kIoError;
    }
    device_->timeout_ms = kNdefCommandTimeoutMs;
    if (!pn532_14443_select_by_uid(device_, &target)) {
        return HiYaKaNdefStatus::kIoError;
    }
    const pn532_ndef_message_t message{&record, 1, 1};
    if (classic_1k) {
        return WriteClassicNdef(device_, target, message);
    }
    bool needs_reselect = false;
    target.subtype = ReadNtagModel(device_, &needs_reselect);
    const int lock_page = DynamicLockPage(target.subtype);
    if (lock_page == 0) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    std::array<uint8_t, 16> cc{};
    std::array<uint8_t, 16> static_lock{};
    std::array<uint8_t, 16> dynamic_lock{};
    if (!pn532_14443_block_read(device_, kType2CcPage, cc.data(), cc.size()) ||
        !pn532_14443_block_read(device_, 2, static_lock.data(), static_lock.size()) ||
        !pn532_14443_block_read(device_, lock_page, dynamic_lock.data(), dynamic_lock.size())) {
        return HiYaKaNdefStatus::kIoError;
    }
    if (cc[0] != kType2Magic || cc[2] == 0) {
        return HiYaKaNdefStatus::kUnformatted;
    }
    if ((cc[1] >> 4) != 1 || cc[2] * 2 > lock_page - kType2FirstPage) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    // Refuse protected or virtualized data before issuing the first WRITE.
    // The dynamic lock page is followed by configuration page 0 with AUTH0.
    if (cc[3] != 0 || static_lock[2] != 0 || static_lock[3] != 0 || dynamic_lock[0] != 0 ||
        dynamic_lock[1] != 0 || (dynamic_lock[2] & 0x3F) != 0 || (dynamic_lock[4] & 0xC0) != 0 ||
        dynamic_lock[7] != 0xFF) {
        return HiYaKaNdefStatus::kReadOnly;
    }
    if (!HasEmptyNdef(Bytes(cc.data() + kType2PageBytes, cc.size() - kType2PageBytes))) {
        return HiYaKaNdefStatus::kOccupied;
    }
    constexpr int max_pages = (kWritableTextBytes + 6 + 5 + 3 + 3) / kType2PageBytes;
    const auto status = pn532_ndef_write_to_selected_card(device_, &message, kType2FirstPage,
                                                          kType2PageBytes, max_pages);
    if (status != PN532_NDEF_OK) {
        return MapNdefStatus(status);
    }

    pn532_ndef_message_parsed_t* raw = nullptr;
    const auto read_status = pn532_ndef_read_card_auto(device_, &target, &raw);
    const NdefMessage verify(raw, pn532_ndef_free_parsed_message);
    std::array<uint8_t, kWritableTextBytes + 6> encoded{};
    const size_t size = pn532_ndef_encode_message(&message, encoded.data(), encoded.size());
    return read_status == PN532_NDEF_OK && verify && size > 0 && verify->raw_data_len == size &&
                   std::equal(encoded.begin(), encoded.begin() + size, verify->raw_data)
               ? HiYaKaNdefStatus::kOk
               : HiYaKaNdefStatus::kIoError;
}

bool HiYaKaPn532::IsFactoryBlankClassic(const HiYaKaNfcTag& tag) {
    if (!IsValidUid(tag) || tag.target_count != 1 || tag.sak != 0x08) {
        return false;
    }
    const auto target = MakeTarget(tag);
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr || target.subtype != PN532_MIFARE_CLASSIC_1K) {
        return false;
    }
    device_->timeout_ms = kNdefCommandTimeoutMs;
    return IsFactoryClassic(device_, target);
}

HiYaKaNdefStatus HiYaKaPn532::InitializeClassicNdefText(const HiYaKaNfcTag& tag,
                                                       std::string_view text) {
    if (!IsValidUid(tag) || tag.target_count != 1 || tag.sak != 0x08) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    const auto target = MakeTarget(tag);
    if (target.subtype != PN532_MIFARE_CLASSIC_1K) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    pn532_ndef_record_t record{};
    TextPayload payload{};
    if (!BuildText(text, &record, &payload)) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    ClassicBlock ndef{};
    const pn532_ndef_message_t message{&record, 1, 1};
    const size_t size = pn532_ndef_encode_message(&message, ndef.data() + 2, ndef.size() - 3);
    if (size == 0) {
        return HiYaKaNdefStatus::kTooLarge;
    }
    ndef[0] = 0x03;
    ndef[1] = static_cast<uint8_t>(size);
    ndef[2 + size] = 0xFE;

    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return HiYaKaNdefStatus::kIoError;
    }
    device_->timeout_ms = kNdefCommandTimeoutMs;
    if (!IsFactoryClassic(device_, target)) {
        return HiYaKaNdefStatus::kOccupied;
    }
    ClassicKey key_b{};
    if (!LoadClassicAdministrationKey(&key_b)) {
        return HiYaKaNdefStatus::kIoError;
    }

    // AN1305 §6.5. Prepare the public NDEF sector before publishing its MAD1 entry.
    constexpr int kMadBlock = 1;
    constexpr int kMadTrailerBlock = 3;
    constexpr int kNdefBlock = 4;
    constexpr int kNdefTrailerBlock = 7;
    ClassicMad mad{};
    mad[2] = 0xE1;
    mad[3] = 0x03;
    mad[0] = ClassicMadCrc(mad);
    ClassicBlock directory{};
    std::copy_n(mad.begin(), directory.size(), directory.begin());
    const auto ndef_trailer = MakeClassicTrailer(kPublicNdefKey, {0x7F, 0x07, 0x88, 0x40}, key_b);
    const auto mad_trailer = MakeClassicTrailer(kPublicMadKey, {0x78, 0x77, 0x88, 0xC1}, key_b);
    const auto write = [&](int block, const ClassicBlock& data) {
        return pn532_14443_block_write(device_, block, data.data(), data.size()) == 0;
    };
    const auto install = [&](int block, const ClassicBlock& data, int trailer_block,
                             const ClassicBlock& trailer, bool& attempted) {
        if (!AuthenticateClassic(device_, target, block, kClassicFactoryKey)) {
            return false;
        }
        attempted = true;
        return write(block, data) && write(trailer_block, trailer) &&
               AuthenticateClassic(device_, target, block, key_b, PN532_MIFARE_CMD_AUTH_B);
    };
    bool ndef_attempted = false;
    bool mad_attempted = false;
    HiYaKaNdefDetails readback{};
    if (install(kNdefBlock, ndef, kNdefTrailerBlock, ndef_trailer, ndef_attempted) &&
        install(kMadBlock, directory, kMadTrailerBlock, mad_trailer, mad_attempted) &&
        AuthenticateClassic(device_, target, kMadBlock, kPublicMadKey) &&
        ReadClassicNdef(device_, target, &readback) == HiYaKaNdefStatus::kOk &&
        readback.record_count == 1 && readback.content == text) {
        return HiYaKaNdefStatus::kOk;
    }

    const auto restore = [&](int sector, int block, int trailer_block) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (IsFactoryClassicSector(device_, target, sector)) {
                return true;
            }
            if ((AuthenticateClassic(device_, target, block, key_b, PN532_MIFARE_CMD_AUTH_B) ||
                 AuthenticateClassic(device_, target, block, kClassicFactoryKey)) &&
                write(block, ClassicBlock{})) {
                write(trailer_block, kClassicFactoryTrailer);
            }
        }
        return IsFactoryClassicSector(device_, target, sector);
    };
    const bool mad_restored = !mad_attempted || restore(0, kMadBlock, kMadTrailerBlock);
    // Keep the public NDEF sector in place if its directory could still reference it.
    const bool ndef_restored = !ndef_attempted ||
                               (mad_restored && restore(1, kNdefBlock, kNdefTrailerBlock));
    return mad_restored && ndef_restored ? HiYaKaNdefStatus::kIoError
                                         : HiYaKaNdefStatus::kInitializationIncomplete;
}

HiYaKaNfcEmulationResult HiYaKaPn532::EmulateNdefText(std::string_view text,
                                                      const std::atomic_bool& cancelled,
                                                      uint16_t timeout_ms) {
    if (cancelled.load()) {
        return HiYaKaNfcEmulationResult::kCancelled;
    }
    pn532_ndef_record_t record{};
    EmulatedPayload payload{};
    if (!BuildText(text, &record, &payload) || timeout_ms == 0) {
        return HiYaKaNfcEmulationResult::kIoError;
    }
    Type4File file{};
    const pn532_ndef_message_t message{&record, 1, 1};
    const size_t size = pn532_ndef_encode_message(&message, file.data() + 2, file.size() - 2);
    if (size == 0) {
        return HiYaKaNfcEmulationResult::kIoError;
    }
    file[0] = static_cast<uint8_t>(size >> 8);
    file[1] = static_cast<uint8_t>(size);
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return HiYaKaNfcEmulationResult::kIoError;
    }
    device_->timeout_ms = kNdefCommandTimeoutMs;
    if (!pn532_set_rf_off(device_)) {
        return HiYaKaNfcEmulationResult::kIoError;
    }
    const uint16_t window_ms = std::min<uint16_t>(timeout_ms, 15000);
    pn532_general_status_t status{};
    const bool status_ok = pn532_get_general_status(device_, &status);
    ESP_LOGI(kTag, "NFC target start: window_ms=%u field_before_wait=%s", window_ms,
             !status_ok ? "unknown" : (status.field_present ? "present" : "absent"));
    const int64_t deadline_us = esp_timer_get_time() + 1000 * window_ms;
    const auto outcome = RunType4Target(device_, file, size + 2, cancelled, deadline_us);
    // Restore SAM and default reader parameters and verify NFC responds again.
    const bool recovered = pn532_recover(device_);
    ESP_LOGI(kTag, "NFC target end: outcome=%u reader_restored=%d", static_cast<unsigned>(outcome),
             recovered);
    return recovered ? outcome : HiYaKaNfcEmulationResult::kIoError;
}

esp_err_t HiYaKaPn532::PowerDown() {
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    pn532_set_rf_off(device_);
    // UM0701 §7.2.11 PowerDown, WakeUpEnable bit 7: the next I2C transaction wakes it.
    constexpr uint8_t kPowerDown = 0x16;
    constexpr uint8_t kWakeOnI2c = 0x80;
    uint8_t status[2] = {};
    size_t received = sizeof(status);
    return pn532_execute_command(device_, kPowerDown, &kWakeOnI2c, 1, status, &received, 200) ? ESP_OK : ESP_FAIL;
}

esp_err_t HiYaKaPn532::Recover() {
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    return pn532_recover(device_) ? ESP_OK : ESP_FAIL;
}

esp_err_t HiYaKaPn532::SetRfOff() {
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    return pn532_set_rf_off(device_) ? ESP_OK : ESP_FAIL;
}

void HiYaKaPn532::Diagnose(HiYaKaScanReport* report) {
    HiYaKaScanReport local{};
    HiYaKaScanReport& out = report ? *report : local;
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        std::printf("HC nfc scan busy\n");
        return;
    }
    auto hex = [](const uint8_t* p, size_t n, char* out, size_t size) {
        size_t o = 0;
        for (size_t i = 0; i < n && o + 3 < size; ++i) o += std::snprintf(out + o, size - o, "%02X", p[i]);
        if (size) out[std::min(o, size - 1)] = '\0';
    };
    pn532_general_status_t gs{};
    out.status_ok = pn532_get_general_status(device_, &gs);
    out.error = gs.error;
    out.external_field = gs.field_present;
    if (out.status_ok) {
        std::printf("HC nfc scan status err=0x%02X external_field=%d targets=%u\n", gs.error, gs.field_present,
                    gs.targets_count);
    } else {
        std::printf("HC nfc scan status failed\n");
    }
    pn532_set_passive_activation_retries(device_, 0x10);
    const bool rf = pn532_set_rf_on(device_);
    out.rf_on = rf;
    vTaskDelay(pdMS_TO_TICKS(20));
    // CIU registers (PN532 SFR map, as in libnfc): TxControl 0x6304 (Tx1RFEn, Tx2RFEn), TxAuto 0x6305,
    // RFCfg 0x6316 (receiver gain), GsNOn 0x6317, CWGsP 0x6318, ModGsP 0x6319.
    const uint8_t regs[] = {0x63, 0x04, 0x63, 0x05, 0x63, 0x16, 0x63, 0x17, 0x63, 0x18, 0x63, 0x19};
    uint8_t values[16];
    size_t got = sizeof(values);
    out.regs_ok = pn532_execute_command(device_, 0x06, regs, sizeof(regs), values, &got, 300) && got >= 1;
    if (out.regs_ok) {
        out.tx_control = values[0];
        char text[40];
        hex(values, got, text, sizeof(text));
        std::printf("HC nfc scan rf_on=%d regs(TxControl,TxAuto,RFCfg,GsNOn,CWGsP,ModGsP)=%s\n", rf, text);
    } else {
        std::printf("HC nfc scan rf_on=%d regs failed\n", rf);
    }
    struct Family {
        const char* name;
        uint8_t params[7];
        size_t len;
    };
    const Family families[] = {
        {"14443A", {0x01, 0x00}, 2},
        {"14443B", {0x01, 0x03, 0x00}, 3},
        {"FeliCa212", {0x01, 0x01, 0x00, 0xFF, 0xFF, 0x01, 0x00}, 7},
        {"FeliCa424", {0x01, 0x02, 0x00, 0xFF, 0xFF, 0x01, 0x00}, 7},
    };
    for (size_t fi = 0; fi < sizeof(families) / sizeof(families[0]); ++fi) {
        const Family& f = families[fi];
        for (int attempt = 0; attempt < 3; ++attempt) {
            uint8_t resp[64];
            size_t n = sizeof(resp);
            const bool ok = pn532_execute_command(device_, 0x4A, f.params, f.len, resp, &n, 1500);
            char text[96];
            hex(resp, ok ? std::min<size_t>(n, 40) : 0, text, sizeof(text));
            std::printf("HC nfc scan family=%s attempt=%d ok=%d len=%u data=%s\n", f.name, attempt, ok,
                        static_cast<unsigned>(ok ? n : 0), text);
            if (ok && n > 0 && resp[0] > 0) {
                out.found[fi] = resp[0];
                pn532_release_target(device_);
                break;
            }
        }
    }
    pn532_set_rf_off(device_);
}
