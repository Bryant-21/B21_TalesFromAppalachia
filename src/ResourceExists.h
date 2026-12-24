#pragma once

#include <RE/B/BSResource.h>
#include <RE/B/BSResource_Stream.h>

namespace b21tfa::resource {

// Resolves the file without opening it. BSResourceNiBinaryStream opens, which starts a 64 KB
// background read for a compressed archive entry; closing that stream unread frees the buffer
// under the pending read and the read then corrupts the heap.
inline RE::BSResource::ErrorCode Locate(const char* path)
{
    RE::BSTSmartPointer<RE::BSResource::Stream> stream;
    const auto error = RE::BSResource::GetOrCreateStream(path, stream);
    return error == RE::BSResource::ErrorCode::kNone && !stream.get() ? RE::BSResource::ErrorCode::kNotExist : error;
}

inline bool Exists(const char* path) { return Locate(path) == RE::BSResource::ErrorCode::kNone; }

} // namespace b21tfa::resource
