#pragma once
#include "image_metadata.hpp"
namespace image_metadata {
struct PeVersion { Field<std::wstring> version, company; };
// Caller serializes access to this retained, readable, synchronous file handle.
// Reads change the handle's file position; no pathname is opened or code loaded.
PeVersion read_pe_version(HANDLE file, std::uint64_t fileSize) noexcept;
}
