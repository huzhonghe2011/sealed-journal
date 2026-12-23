#pragma once
#include "../util/types.hpp"

namespace ej {
// Before write() the archive is untouched. From the first attempted write
// through flush(), even a failing call can have persisted part or all of it.
template<class Output>
void durable_append(Output& file, uint64_t offset, View record, bool& uncertain, bool policy = false) {
    if (uncertain) throw Error("Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    if (!policy) file.seek(offset);
    try {
        // A policy transaction has already pinned its intended new boundary.
        if (policy) file.seek(offset);
        file.write(record);
        file.flush();
    } catch (...) {
        uncertain = true;
        throw Error(policy ? "Policy commit uncertain. Preserve the files and restore only a trusted complete archive." :
                            "Commit uncertain. Keep the draft, reopen and inspect the last entry before retrying.");
    }
}
} // namespace ej
