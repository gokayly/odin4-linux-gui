#include "engine_bridge.h"

#include "core/logger.h"
#include "core/odin_types.h"
#include "protocol/thor_protocol.h"
#include "usb/usb_device.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iomanip>
#include <libusb.h>
#include <sstream>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

std::string to_lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string to_upper_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

std::string clean_fixed_field(const char* field, size_t max_len) {
    size_t n = 0;
    while (n < max_len && field[n] != '\0') ++n;
    std::string s(field, n);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.pop_back();
    }
    return s;
}

bool parse_octal_u64(const char* field, size_t len, uint64_t& out) {
    out = 0;
    size_t i = 0;
    while (i < len && (field[i] == ' ' || field[i] == '\t')) ++i;
    if (i < len && field[i] == '\0') return true;
    for (; i < len; ++i) {
        auto c = static_cast<unsigned char>(field[i]);
        if (c == '\0' || c == ' ' || c == '\t') break;
        if (c < '0' || c > '7') return false;
        out = (out << 3) + static_cast<uint64_t>(c - '0');
    }
    return true;
}

bool parse_tar_size(const char* field, size_t len, uint64_t& out) {
    auto marker = static_cast<unsigned char>(field[0]);
    if ((marker & 0x80U) == 0) return parse_octal_u64(field, len, out);
    if (marker != 0x80U) return false;
    out = 0;
    for (size_t i = 1; i < len; ++i) {
        out = (out << 8) | static_cast<unsigned char>(field[i]);
    }
    return true;
}

bool is_all_zero_512(const char* buf) {
    for (int i = 0; i < 512; ++i) {
        if (buf[i] != 0) return false;
    }
    return true;
}

bool read_sysfs_hex16(const fs::path& p, uint16_t& out) {
    std::ifstream f(p);
    if (!f) return false;
    std::string s;
    std::getline(f, s);
    return parse_hex_u16_str(s, out);
}

bool read_sysfs_int(const fs::path& p, int& out) {
    std::ifstream f(p);
    if (!f) return false;
    int v = 0;
    f >> v;
    if (!f) return false;
    out = v;
    return true;
}

std::string read_sysfs_line(const fs::path& p) {
    std::ifstream f(p);
    if (!f) return {};
    std::string s;
    std::getline(f, s);
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

void enrich_from_sysfs(DeviceInfo& dev) {
    std::error_code ec;
    const fs::path sys_usb("/sys/bus/usb/devices");
    if (!fs::exists(sys_usb, ec)) return;

    for (const auto& entry : fs::directory_iterator(sys_usb, ec)) {
        if (ec) break;
        int bus = -1, addr = -1;
        if (!read_sysfs_int(entry.path() / "busnum", bus)) continue;
        if (!read_sysfs_int(entry.path() / "devnum", addr)) continue;
        if (bus == dev.bus && addr == dev.address) {
            read_sysfs_hex16(entry.path() / "idVendor", dev.vid);
            read_sysfs_hex16(entry.path() / "idProduct", dev.pid);
            std::string prod = read_sysfs_line(entry.path() / "product");
            std::string mfg = read_sysfs_line(entry.path() / "manufacturer");
            if (!prod.empty()) {
                dev.product = (!mfg.empty() && prod.find(mfg) == std::string::npos) ? (mfg + " " + prod) : prod;
            }
            break;
        }
    }
}

PitRow pit_entry_to_row(const PitEntry& e) {
    PitRow r;
    r.identifier = e.identifier;
    r.partition_name = clean_fixed_field(e.partition_name, 32);
    r.file_name = clean_fixed_field(e.file_name, 32);
    r.fota_name = clean_fixed_field(e.fota_name, 32);
    r.block_size_or_offset = e.block_size_or_offset;
    r.block_count = e.block_count;
    r.binary_type = e.binary_type;
    r.device_type = e.device_type;
    r.attributes = e.attributes;
    r.update_attributes = e.update_attributes;
    return r;
}

}

std::vector<DeviceInfo> list_devices_detailed(const OdinConfig& cfg) {
    std::vector<DeviceInfo> out;
    auto paths = odin4_list_devices(cfg);
    for (const auto& p : paths) {
        DeviceInfo info;
        info.path = p;
        info.can_access = (::access(p.c_str(), R_OK | W_OK) == 0);

        int bus = 0, addr = 0;
        if (std::sscanf(p.c_str(), "/dev/bus/usb/%d/%d", &bus, &addr) == 2) {
            info.bus = bus;
            info.address = addr;
            info.label = std::format("USB {:03d}:{:03d}", bus, addr);
            enrich_from_sysfs(info);
        } else {
            info.label = p;
        }

        if (info.vid == 0) info.vid = SAMSUNG_VID;
        if (info.product.empty()) {
            info.product = (info.pid != 0)
                               ? std::format("Samsung Download Mode ({:04X}:{:04X})", info.vid, info.pid)
                               : "Samsung Download Mode";
        }
        out.push_back(std::move(info));
    }
    return out;
}

ArchiveSummary inspect_archive(const std::string& path) {
    ArchiveSummary s;
    s.path = path;
    s.filename = fs::path(path).filename().string();

    std::error_code ec;
    if (!fs::exists(path, ec) || !fs::is_regular_file(path, ec)) {
        s.error = "File not found";
        return s;
    }

    s.file_size = fs::file_size(path, ec);
    if (ec) {
        s.error = "Unable to read file size";
        return s;
    }

    const std::string lower = to_lower_str(s.filename);
    const std::string upper = to_upper_str(s.filename);
    s.has_md5_suffix = lower.ends_with(".tar.md5");
    s.is_home_csc = upper.starts_with("HOME_CSC") || upper.find("_HOME_CSC") != std::string::npos;
    s.is_wipe_csc = !s.is_home_csc && (upper.starts_with("CSC_") || upper.starts_with("CSC-"));

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        s.error = "Unable to open archive";
        return s;
    }

    char header[512];
    std::string pending_gnu_long;
    std::string pending_pax_path;
    bool has_pax_size = false;
    uint64_t pax_size = 0;
    int entry_guard = 0;

    while (entry_guard++ < 4096) {
        auto pos = file.tellg();
        if (pos < 0 || static_cast<uint64_t>(pos) + 512 > s.file_size) break;
        file.read(header, 512);
        if (file.gcount() != 512) break;
        if (is_all_zero_512(header)) break;

        uint64_t data_size = 0;
        if (!parse_tar_size(header + 124, 12, data_size)) break;
        char typeflag = header[156];

        if (has_pax_size && typeflag != 'x' && typeflag != 'g' && typeflag != 'L') {
            data_size = pax_size;
            has_pax_size = false;
        }

        if (typeflag == 'L' && data_size > 0 && data_size <= 65536) {
            std::string buf(static_cast<size_t>(data_size), '\0');
            file.read(buf.data(), static_cast<std::streamsize>(data_size));
            auto nul = buf.find('\0');
            if (nul != std::string::npos) buf.resize(nul);
            pending_gnu_long = buf;
            uint64_t pad = (512 - (data_size % 512)) % 512;
            file.seekg(static_cast<std::streamoff>(pad), std::ios::cur);
            continue;
        }

        if ((typeflag == 'x' || typeflag == 'g') && data_size > 0 && data_size <= 65536) {
            std::string pax(static_cast<size_t>(data_size), '\0');
            file.read(pax.data(), static_cast<std::streamsize>(data_size));
            size_t off = 0;
            while (off < pax.size()) {
                size_t nl = pax.find('\n', off);
                size_t end = (nl == std::string::npos) ? pax.size() : nl;
                std::string line = pax.substr(off, end - off);
                size_t sp = line.find(' ');
                if (sp != std::string::npos) {
                    std::string kv = line.substr(sp + 1);
                    size_t eq = kv.find('=');
                    if (eq != std::string::npos) {
                        std::string k = kv.substr(0, eq);
                        std::string v = kv.substr(eq + 1);
                        if (k == "path") {
                            pending_pax_path = v;
                        } else if (k == "size" && typeflag == 'x') {
                            try {
                                pax_size = std::stoull(v);
                                has_pax_size = true;
                            } catch (...) {}
                        }
                    }
                }
                if (nl == std::string::npos) break;
                off = nl + 1;
            }
            uint64_t pad = (512 - (data_size % 512)) % 512;
            file.seekg(static_cast<std::streamoff>(pad), std::ios::cur);
            continue;
        }

        std::string name;
        if (!pending_gnu_long.empty()) {
            name = pending_gnu_long;
            pending_gnu_long.clear();
        } else if (!pending_pax_path.empty()) {
            name = pending_pax_path;
            pending_pax_path.clear();
        } else {
            name = clean_fixed_field(header, 100);
            if (std::memcmp(header + 257, "ustar", 5) == 0) {
                std::string prefix = clean_fixed_field(header + 345, 155);
                if (!prefix.empty()) name = prefix + "/" + name;
            }
        }

        if ((typeflag == 0 || typeflag == '0') && !name.empty()) {
            ArchiveEntryInfo item;
            item.name = name;
            item.size = data_size;
            std::string nl = to_lower_str(name);
            item.is_lz4 = nl.ends_with(".lz4");
            item.is_pit = nl.ends_with(".pit");
            s.entries.push_back(std::move(item));
        }

        uint64_t padded = data_size + ((512 - (data_size % 512)) % 512);
        file.seekg(static_cast<std::streamoff>(padded), std::ios::cur);
        if (!file) break;
    }

    s.valid = true;
    return s;
}

bool parse_pit_file(const std::string& path, std::vector<PitRow>& out_rows, std::string& out_error) {
    out_rows.clear();
    out_error.clear();

    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        out_error = "Unable to open PIT file: " + path;
        return false;
    }
    auto sz = f.tellg();
    if (sz < 28 || sz > 2 * 1024 * 1024) {
        out_error = "Invalid PIT file size";
        return false;
    }
    std::vector<unsigned char> data(static_cast<size_t>(sz));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(data.data()), sz);
    if (!f) {
        out_error = "Failed to read PIT file";
        return false;
    }

    auto read_u32 = [&](size_t off) -> uint32_t {
        uint32_t v = 0;
        std::memcpy(&v, data.data() + off, sizeof(v));
        return le32_to_h(v);
    };

    const uint32_t magic = read_u32(0);
    if (magic != 0x12349876) {
        out_error = std::format("Invalid PIT header magic: 0x{:08X} (expected 0x12349876)", magic);
        return false;
    }

    const uint32_t count = read_u32(4);
    if (count == 0 || count > 512) {
        out_error = std::format("Invalid PIT entry count: {}", count);
        return false;
    }

    const size_t required = 28 + static_cast<size_t>(count) * 132;
    if (data.size() < required) {
        out_error = std::format("PIT truncated ({} < {} bytes)", data.size(), required);
        return false;
    }

    out_rows.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        size_t off = 28 + static_cast<size_t>(i) * 132;
        PitEntry e{};
        e.binary_type = read_u32(off + 0);
        e.device_type = read_u32(off + 4);
        e.identifier = read_u32(off + 8);
        e.attributes = read_u32(off + 12);
        e.update_attributes = read_u32(off + 16);
        e.block_size_or_offset = read_u32(off + 20);
        e.block_count = read_u32(off + 24);
        e.file_offset = read_u32(off + 28);
        e.file_size = read_u32(off + 32);
        std::memcpy(e.partition_name, data.data() + off + 36, 32);
        std::memcpy(e.file_name, data.data() + off + 68, 32);
        std::memcpy(e.fota_name, data.data() + off + 100, 32);
        out_rows.push_back(pit_entry_to_row(e));
    }
    return true;
}

bool read_device_pit(const OdinConfig& cfg, std::vector<PitRow>& out_rows, std::string& out_error) {
    out_rows.clear();
    out_error.clear();

    odin4_init(cfg);

    UsbSelectionCriteria criteria;
    if (cfg.has_vid) {
        criteria.has_vid = true;
        criteria.vid = cfg.vid;
    }
    if (cfg.has_pid) {
        criteria.has_pid = true;
        criteria.pid = cfg.pid;
    }
    if (cfg.has_usb_interface) {
        criteria.has_interface = true;
        criteria.interface_number = cfg.usb_interface;
    }

    UsbDevice usb;
    if (!usb.open_device(cfg.device_path, criteria)) {
        if (usb.get_last_open_error() == UsbOpenError::AccessDenied) {
            out_error = "USB permission denied (install udev rule 60-odin4.rules)";
        } else {
            out_error = "Could not open Download Mode device";
        }
        return false;
    }

    if (!usb.handshake()) {
        out_error = "Thor USB handshake failed";
        return false;
    }
    log_info("Handshake successful (PIT read).");

    if (!usb.begin_session()) {
        out_error = "Failed to begin Thor session";
        return false;
    }

    PitTable pit;
    if (!usb.request_pit(pit)) {
        usb.end_session();
        (void)usb.reset_link();
        out_error = "Failed to retrieve PIT from device";
        return false;
    }

    usb.end_session();
    (void)usb.reset_link();

    out_rows.reserve(pit.entries.size());
    for (const auto& e : pit.entries) {
        out_rows.push_back(pit_entry_to_row(e));
    }
    log_info(std::format("PIT retrieved safely: {} partitions.", out_rows.size()));
    return true;
}

SlotKind smart_detect_slot(const std::string& path) {
    const std::string name = to_upper_str(fs::path(path).filename().string());
    if (name.starts_with("BL_") || name.starts_with("BL-") || name.find("_BL_") != std::string::npos)
        return SlotKind::BL;
    if (name.starts_with("AP_") || name.starts_with("AP-") || name.find("_AP_") != std::string::npos)
        return SlotKind::AP;
    if (name.starts_with("CP_") || name.starts_with("CP-") || name.find("_CP_") != std::string::npos)
        return SlotKind::CP;
    if (name.starts_with("HOME_CSC") || name.starts_with("CSC_") || name.starts_with("CSC-") ||
        name.find("_CSC_") != std::string::npos)
        return SlotKind::CSC;
    if (name.starts_with("UMS_") || name.starts_with("USERDATA"))
        return SlotKind::UMS;
    return SlotKind::Unknown;
}

std::string format_bytes(uint64_t bytes) {
    constexpr double kKiB = 1024.0;
    constexpr double kMiB = kKiB * 1024.0;
    constexpr double kGiB = kMiB * 1024.0;
    if (bytes >= static_cast<uint64_t>(kGiB))
        return std::format("{:.2f} GB", static_cast<double>(bytes) / kGiB);
    if (bytes >= static_cast<uint64_t>(kMiB))
        return std::format("{:.1f} MB", static_cast<double>(bytes) / kMiB);
    if (bytes >= static_cast<uint64_t>(kKiB))
        return std::format("{:.1f} KB", static_cast<double>(bytes) / kKiB);
    return std::format("{} B", bytes);
}

std::string format_exit_code(OdinExitCode code, bool tr) {
    switch (code) {
    case OdinExitCode::Success:
        return tr ? "İşlem başarıyla tamamlandı (0)" : "Operation completed successfully (0)";
    case OdinExitCode::Usage:
        return tr ? "Geçersiz yapılandırma/argüman (1)" : "Invalid configuration/usage (1)";
    case OdinExitCode::Usb:
        return tr ? "USB bağlantı veya izin hatası (2)" : "USB connection or permission error (2)";
    case OdinExitCode::Protocol:
        return tr ? "Thor protokol iletişim hatası (3)" : "Thor protocol communication error (3)";
    case OdinExitCode::Pit:
        return tr ? "PIT veya model uyumluluk hatası (4)" : "PIT or model compatibility error (4)";
    case OdinExitCode::Firmware:
        return tr ? "Yazılım paketi veya MD5 doğrulama hatası (5)" : "Firmware archive or MD5 error (5)";
    default:
        return tr ? std::format("Bilinmeyen hata kodu ({})", static_cast<int>(code))
                  : std::format("Unknown error code ({})", static_cast<int>(code));
    }
}

bool parse_hex_u16_str(const std::string& s, uint16_t& out) {
    std::string v;
    for (unsigned char c : s) {
        if (!std::isspace(c)) v.push_back(static_cast<char>(c));
    }
    if (v.starts_with("0x") || v.starts_with("0X")) v = v.substr(2);
    if (v.empty() || v.size() > 4) return false;
    for (unsigned char c : v) {
        if (!std::isxdigit(c)) return false;
    }
    try {
        out = static_cast<uint16_t>(std::stoul(v, nullptr, 16));
        return true;
    } catch (...) {
        return false;
    }
}

bool is_udev_rule_installed() {
    std::error_code ec;
    const char* dirs[] = {"/etc/udev/rules.d", "/usr/lib/udev/rules.d", "/lib/udev/rules.d"};
    for (const char* d : dirs) {
        if (!fs::exists(d, ec)) continue;
        for (const auto& entry : fs::directory_iterator(d, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            const std::string fname = to_lower_str(entry.path().filename().string());
            if (!fname.ends_with(".rules")) continue;
            if (fname.find("odin") != std::string::npos || fname.find("heimdall") != std::string::npos ||
                fname.find("android") != std::string::npos || fname.find("samsung") != std::string::npos) {
                std::ifstream f(entry.path());
                std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                std::string low = to_lower_str(content);
                if (low.find("04e8") != std::string::npos &&
                    low.find("id_mm_device_ignore") != std::string::npos &&
                    low.find("subsystem==\"tty\"") != std::string::npos) {
                    return true;
                }
            }
        }
    }
    return false;
}

std::string get_udev_rules_content() {
    return "# Samsung Download Mode devices (USB access + ModemManager ignore)\n"
           "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"04e8\", ATTR{idProduct}==\"6601\", MODE=\"0660\", TAG+=\"uaccess\", GROUP=\"plugdev\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n"
           "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"04e8\", ATTR{idProduct}==\"685d\", MODE=\"0660\", TAG+=\"uaccess\", GROUP=\"plugdev\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n"
           "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"04e8\", ATTR{idProduct}==\"68c3\", MODE=\"0660\", TAG+=\"uaccess\", GROUP=\"plugdev\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n"
           "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"04e8\", ATTR{idProduct}==\"68ef\", MODE=\"0660\", TAG+=\"uaccess\", GROUP=\"plugdev\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n"
           "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"04e8\", ATTR{idProduct}==\"4eee\", MODE=\"0660\", TAG+=\"uaccess\", GROUP=\"plugdev\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n"
           "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"04e8\", ATTR{idProduct}==\"4eef\", MODE=\"0660\", TAG+=\"uaccess\", GROUP=\"plugdev\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n"
           "SUBSYSTEM==\"tty\", ATTRS{idVendor}==\"04e8\", ATTRS{idProduct}==\"685d\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n"
           "SUBSYSTEM==\"tty\", ATTRS{idVendor}==\"04e8\", ATTRS{idProduct}==\"6601\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n"
           "SUBSYSTEM==\"tty\", ATTRS{idVendor}==\"04e8\", ATTRS{idProduct}==\"68c3\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n";
}

std::string get_default_log_path() {
    const char* xdg = std::getenv("XDG_STATE_HOME");
    fs::path dir;
    if (xdg && xdg[0]) {
        dir = fs::path(xdg) / "odin4-studio";
    } else if (const char* home = std::getenv("HOME"); home && home[0]) {
        dir = fs::path(home) / ".local" / "share" / "odin4-studio";
    } else {
        dir = fs::temp_directory_path() / "odin4-studio";
    }
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / "odin4.log").string();
}
