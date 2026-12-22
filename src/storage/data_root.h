#pragma once
// The Ludoris-owned data directory and the only gateway for deleting files: OwnedPath.
#include "../domain/result.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::storage {

// A path proven to be (a) lexically under the data root, (b) free of ".." escapes, reserved device names and alternate
// streams, and (c) free of reparse points (symlinks/junctions/mount points) in every existing component below the root.
class OwnedPath {
public:
    const std::filesystem::path& path() const { return path_; }
    const std::filesystem::path& relative() const { return relative_; }
    std::string relativeUtf8() const;   // forward-slash form, as stored in the database

private:
    friend class DataRoot;
    OwnedPath(std::filesystem::path p, std::filesystem::path rel) : path_(std::move(p)), relative_(std::move(rel)) {}
    std::filesystem::path path_;
    std::filesystem::path relative_;
};

enum class Dir { Db, SessionsStaging, SessionsCommitted, Artwork, Cache, Logs, Tmp, Exports };

struct RemovalCounts {
    std::int64_t files = 0;
    std::int64_t directories = 0;
    std::int64_t links = 0;      // reparse points removed as links, never followed
    std::int64_t bytes = 0;
};

class DataRoot {
public:
    // dataDirOverride empty -> %LOCALAPPDATA%\Ludoris. Creates the standard subdirectories when create is true.
    static Result<DataRoot> open(const std::filesystem::path& dataDirOverride, bool create = true);

    const std::filesystem::path& root() const { return root_; }
    std::filesystem::path dir(Dir d) const;
    std::filesystem::path dbFile() const { return dir(Dir::Db) / L"ludoris.db"; }

    // Accepts a relative path (relative to the root) or an absolute path under the root.
    Result<OwnedPath> resolve(const std::filesystem::path& relOrAbs) const;
    Result<OwnedPath> resolveUtf8(std::string_view relOrAbs) const;

    // Deletion (the only deletion API; takes an OwnedPath so unsafe paths cannot reach it).
    // Reparse points found inside a tree are removed as links and never followed.
    Result<RemovalCounts> removeFile(const OwnedPath& p) const;
    Result<RemovalCounts> removeTree(const OwnedPath& p) const;   // the directory itself is removed too
    Result<RemovalCounts> clearDirectory(const OwnedPath& p) const;  // children only

    // Measures a directory tree without following reparse points.
    Result<RemovalCounts> measure(const OwnedPath& p) const;

    // Creates a directory (and parents) under the root.
    Status ensureDirectory(const OwnedPath& p) const;

private:
    explicit DataRoot(std::filesystem::path root) : root_(std::move(root)) {}
    std::filesystem::path root_;
};

}  // namespace ludoris::storage
