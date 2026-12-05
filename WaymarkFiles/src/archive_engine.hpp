#pragma once
#include <windows.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
namespace archive_engine {
enum class Format { Zip, SevenZip };
enum class Collision { Fail, Skip, Rename, Replace };
enum class Status { Complete, Partial, Cancelled, Failed };
struct Limits { uint64_t maxEntries=100000, maxFileBytes=16ull*1024*1024*1024, maxTotalBytes=64ull*1024*1024*1024; size_t maxPathChars=240; };
enum class Phase { Preflight, Compressing, Extracting, Committing };
struct Progress { uint64_t completed=0,total=0; std::wstring current; Phase phase=Phase::Preflight; };
struct Options {
 std::wstring enginePath, password;
 Collision collision=Collision::Fail;
 unsigned level=5;
 bool encryptNames=false, preserveModified=true, replaceOutput=false;
 Limits limits;
 // Called on the operation worker thread; return false to cancel. Never call UI controls directly.
 std::function<bool(const Progress&)> progress;
 // Optional volume capability provider for extraction tests.
 std::function<bool(HANDLE)> destinationStreams;
};
struct Entry { std::wstring path; uint64_t size=0; bool directory=false; FILETIME modified{}; bool sizeKnown=true; };
struct Result { Status status=Status::Failed; std::wstring message,output; uint64_t items=0,skipped=0; };
// Normalizes safe leading ./ and separators in-place; rejects links in List before this check.
bool ValidateEntries(std::vector<Entry>& entries,const Limits&,std::wstring& error);
Result List(const std::wstring& source,const Options&,std::vector<Entry>& entries);
Result Compress(const std::vector<std::wstring>& sources,const std::wstring& output,Format,const Options&);
Result Extract(const std::wstring& source,const std::wstring& destination,const Options&);
}


