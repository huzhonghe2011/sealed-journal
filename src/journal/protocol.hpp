#pragma once
#include "serializer.hpp"

namespace ej {
enum class Protocol : uint32_t { v1 = 1, v2 = 2 };
inline constexpr Protocol latest_protocol = Protocol::v2;
enum class FileKind : uint32_t { data = 1, keys = 2 };

inline Protocol detect_protocol(View beginning, FileKind kind) {
    Reader r(beginning);
    const auto magic = r.take(4);
    const auto version = r.u32();
    if (equal(magic, ascii("SJAF"))) {
        if (version != 2) throw Unsupported("Unsupported journal version or algorithm.");
        return Protocol::v2;
    }
    const auto legacy = kind == FileKind::data ? "EJD1" : "EJK1";
    require(equal(magic, ascii(legacy)), "Invalid magic.");
    if (version != 1) throw Unsupported("Unsupported journal version or algorithm.");
    return Protocol::v1;
}
} // namespace ej
