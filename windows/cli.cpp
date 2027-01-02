// SPDX-License-Identifier: MIT
#include "platform.hpp"

#include <charconv>
#include <iostream>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#endif

namespace diskbridge::app {
namespace {
std::string quote(std::string_view text) {
    std::string out("\"");
    constexpr char digits[] = "0123456789abcdef";
    for (char ch : text) {
        auto c = static_cast<unsigned char>(ch);
        if (c < 32 || c == 127) {
            out += "\\u00";
            out += digits[c >> 4];
            out += digits[c & 15];
        } else {
            if (ch == '"' || ch == '\\') out += '\\';
            out += ch;
        }
    }
    out += '"';
    return out;
}

unsigned number(std::string_view value) {
    unsigned n = 0;
    auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), n);
    if (error != std::errc() || end != value.data() + value.size()) throw Error("Expected a numeric index");
    return n;
}

std::string command(std::vector<std::string> args) {
    if (args.empty() || args.front() == "--help") return
        "Disk Bridge | APFS read-only preview\n"
        "  db-apfs usb\n"
        "  db-apfs volumes IMAGE\n"
        "  db-apfs list IMAGE [/folder] [--volume INDEX]\n"
        "  db-apfs export IMAGE /file-or-folder NEW_FOLDER [--volume INDEX]\n"
        "On Windows use usb:N for a physical USB disk listed by the usb command.\n"
        "Export copies ordinary file contents, not macOS metadata. No edits to the source.";
    std::ostringstream out;
    if (args[0] == "usb" && args.size() == 1) {
        out << '[';
        bool first = true;
        for (auto id : usb_disks()) {
            if (!first) out << ',';
            out << quote("usb:" + std::to_string(id));
            first = false;
        }
        out << ']';
        return out.str();
    }
    std::optional<unsigned> index;
    if (args.size() >= 4 && args[args.size() - 2] == "--volume") {
        index = number(args.back());
        args.resize(args.size() - 2);
    }
    const auto& cmd = args[0];
    if (!((cmd == "volumes" && args.size() == 2 && !index) ||
          (cmd == "list" && (args.size() == 2 || args.size() == 3)) ||
          (cmd == "export" && args.size() == 4))) throw Error("Bad arguments. Run db-apfs --help");
    const auto& path = args[1];
    auto source = path.starts_with("usb:") ? open_usb(number(std::string_view(path).substr(4)))
                                           : open_image(local_path(path));
    const auto vols = volumes(*source);
    if (cmd == "volumes") {
        out << '[';
        for (std::size_t i = 0; i < vols.size(); ++i) {
            const auto& v = vols[i];
            if (i) out << ',';
            out << "{\"index\":" << i << ",\"name\":" << quote(v.name)
                << ",\"readable\":" << (v.available() ? "true" : "false")
                << ",\"reason\":" << quote(v.unavailable) << ",\"checkpoint\":" << v.checkpoint << '}';
        }
        out << ']';
        return out.str();
    }
    if (!index && vols.size() != 1) throw Error("Use volumes, then specify --volume INDEX");
    if (index.value_or(0) >= vols.size()) throw Error("Invalid APFS volume index");
    Reader reader(*source, vols[index.value_or(0)]);
    if (cmd == "list") {
        auto dir = reader.find(args.size() == 3 ? args[2] : "/");
        const auto entries = reader.children(dir.id);
        out << '[';
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto& entry = entries[i];
            if (i) out << ',';
            out << "{\"name\":" << quote(entry.name) << ",\"type\":\""
                << (entry.kind == Kind::folder ? "directory" : entry.kind == Kind::file ? "file" : "unsupported")
                << "\",\"bytes\":" << entry.size << ",\"reason\":" << quote(entry.reason)
                << ",\"portable\":" << (portable_name(entry.name) ? "true" : "false") << '}';
        }
        out << ']';
        reader.check();
    } else {
        auto result = copy_out(*source, reader, args[2], local_path(args[3]));
        out << "{\"verified\":true,\"files\":" << result.files << ",\"directories\":" << result.folders
            << ",\"bytes\":" << result.bytes << '}';
    }
    return out.str();
}

void print(const std::string& value, bool error) {
#ifdef _WIN32
    auto handle = GetStdHandle(error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    DWORD mode{};
    if (GetConsoleMode(handle, &mode) && valid_utf8(value)) {
        auto wide = local_path(value + "\n").wstring();
        std::size_t pos = 0;
        while (pos != wide.size()) {
            DWORD written = 0;
            auto left = wide.size() - pos;
            DWORD size = static_cast<DWORD>(left > 8192 ? 8192 : left);
            if (!WriteConsoleW(handle, wide.data() + pos, size, &written, nullptr) || !written) break;
            pos += written;
        }
        return;
    }
#endif
    (error ? std::cerr : std::cout) << value << '\n';
}
} // namespace
} // namespace diskbridge::app

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[])
#else
int main(int argc, char* argv[])
#endif
{
    using namespace diskbridge::app;
    try {
        std::vector<std::string> args;
        for (int i = 1; i < argc; ++i) args.push_back(utf8(argv[i]));
        print(command(std::move(args)), false);
        return 0;
    } catch (const std::exception& e) {
        print(std::string("Disk Bridge: ") + e.what(), true);
        return 1;
    }
}
