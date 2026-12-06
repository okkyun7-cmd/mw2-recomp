#pragma once
// Puts a file that was written beside its place into its place, over the file
// that is there.
//
// std::rename does not do that on Windows: the C runtime's rename fails when
// the new name exists, so a program that wrote "<file>.tmp" and renamed it
// onto "<file>" committed once and then failed at every later save (the
// shader cache: "failed to commit shader cache" in every Windows run after the
// first save). std::filesystem::rename replaces what is there on every
// platform this builds for (POSIX rename(2); MoveFileExW with
// MOVEFILE_REPLACE_EXISTING on Windows), and a run that ends halfway through
// leaves the file it had, not a half-written one.
#include <filesystem>
#include <string>
#include <system_error>

namespace file_commit
{
    // True when `place` is now what `written` was; `written` is then gone.
    // False leaves both as they were, with `error` saying why.
    inline bool Replace(const std::string& written, const std::string& place, std::error_code& error)
    {
        std::filesystem::rename(written, place, error);
        return !error;
    }
}
