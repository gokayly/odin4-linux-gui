#pragma once

#include <odin4/odin4.h>
#include <cstdint>
#include <string>
#include <vector>

struct DeviceInfo {
    std::string path;
    int bus = 0;
    int address = 0;
    uint16_t vid = 0;
    uint16_t pid = 0;
    std::string label;
    std::string product;
    bool can_access = true;
};

struct ArchiveEntryInfo {
    std::string name;
    uint64_t size = 0;
    bool is_lz4 = false;
    bool is_pit = false;
};

struct ArchiveSummary {
    bool valid = false;
    std::string path;
    std::string filename;
    uint64_t file_size = 0;
    bool has_md5_suffix = false;
    bool is_home_csc = false;
    bool is_wipe_csc = false;
    std::vector<ArchiveEntryInfo> entries;
    std::string error;
};

struct PitRow {
    uint32_t identifier = 0;
    std::string partition_name;
    std::string file_name;
    std::string fota_name;
    uint32_t block_size_or_offset = 0;
    uint32_t block_count = 0;
    uint32_t binary_type = 0;
    uint32_t device_type = 0;
    uint32_t attributes = 0;
    uint32_t update_attributes = 0;
};

enum class SlotKind : int { BL = 0, AP = 1, CP = 2, CSC = 3, UMS = 4, Unknown = -1 };

std::vector<DeviceInfo> list_devices_detailed(const OdinConfig& cfg);
ArchiveSummary inspect_archive(const std::string& path);
bool parse_pit_file(const std::string& path, std::vector<PitRow>& out_rows, std::string& out_error);
bool read_device_pit(const OdinConfig& cfg, std::vector<PitRow>& out_rows, std::string& out_error);

SlotKind smart_detect_slot(const std::string& path);
std::string format_bytes(uint64_t bytes);
std::string format_exit_code(OdinExitCode code, bool turkish);
bool parse_hex_u16_str(const std::string& s, uint16_t& out);
bool is_udev_rule_installed();
std::string get_udev_rules_content();
std::string get_default_log_path();
