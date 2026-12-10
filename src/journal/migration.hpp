#pragma once
#include "journal.hpp"
#include <functional>

namespace ej {
enum class MigrationPhase { checking, copying, comparing, publishing };
using MigrationProgress = std::function<bool(MigrationPhase, uint64_t done, uint64_t total)>;
struct MigrationCancelled : Error { MigrationCancelled() : Error("Migration cancelled.") {} };

class Migration {
    struct Route {
        Protocol from, to;
        void (*run)(Journal&, const Path&, View, View, View, const MigrationProgress&);
    };
    static const Route routes_[];
    static void v1_to_v2(Journal&, const Path&, View, View, View, const MigrationProgress&);
public:
    static std::vector<Protocol> targets(Protocol source);
    // Source is held open for the entire operation. Callbacks must not reenter it.
    static void run(Journal& source, Protocol target_version, const Path& target,
                    View source_password, View target_password, View target_write_password = {},
                    const MigrationProgress& = {});
};
} // namespace ej
