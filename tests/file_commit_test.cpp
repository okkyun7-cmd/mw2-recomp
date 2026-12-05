// What file_commit::Replace promises: a file written beside its place goes into
// its place whether or not the place has a file already (runtime/file_commit.h).
//
// The shader cache is saved that way (renderer_pipelines.cpp, WriteShaderCache:
// "<cache>.tmp", then the commit) every few seconds of a run. On Windows the C
// runtime's rename refuses a place that exists, so the first save committed and
// every later one logged "failed to commit shader cache" and left the cache as
// the first save had it. Written twice here: the second content is what is read
// back. With the commit made by std::rename the checks that need an existing
// place fail on Windows (and pass on Linux, where rename replaces).
//
// Needs no game files; writes only under a folder of its own in the temporary
// directory.
#include "file_commit.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    int g_checks = 0, g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        g_checks++;
        if (ok) return;
        g_failures++;
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    }

    void Write(const fs::path& path, const std::string& bytes)
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
    }

    std::string Read(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    // The save as WriteShaderCache makes it: the temporary beside the place, then the commit.
    bool Save(const fs::path& place, const std::string& bytes, std::string& why)
    {
        const std::string tmp = place.string() + ".tmp";
        Write(tmp, bytes);
        std::error_code error;
        const bool ok = file_commit::Replace(tmp, place.string(), error);
        why = error.message();
        if (!ok) fs::remove(tmp, error);
        return ok;
    }
}

int main()
{
    std::error_code ec;
    const fs::path folder = fs::temp_directory_path(ec) / "mw2-file-commit-test";
    fs::remove_all(folder, ec);
    fs::create_directories(folder, ec);
    const fs::path cache = folder / "cache.bin";
    std::string why;

    // The first save: no file in the place.
    Check(Save(cache, "first", why), "the first save commits (" + why + ")");
    Check(Read(cache) == "first", "the first save is what is read back");
    Check(!fs::exists(cache.string() + ".tmp"), "the first save leaves no temporary file");

    // The second save, over the file the first left: the case Windows refused.
    Check(Save(cache, "the second, longer than the first", why), "the second save commits (" + why + ")");
    Check(Read(cache) == "the second, longer than the first", "the second content is what is read back");
    Check(!fs::exists(cache.string() + ".tmp"), "the second save leaves no temporary file");

    // A shorter one over a longer: nothing of the old tail is left.
    Check(Save(cache, "3rd", why), "a shorter save over a longer one commits (" + why + ")");
    Check(Read(cache) == "3rd", "nothing of the longer file is left after a shorter one");

    // Many saves in a row, as a run makes them (every few seconds).
    bool all = true;
    for (int i = 0; i < 50; i++)
    {
        const std::string bytes = std::string(size_t(i) * 37 + 1, char('a' + i % 26));
        all = all && Save(cache, bytes, why) && Read(cache) == bytes;
    }
    Check(all, "fifty saves in a row each commit and read back");

    // A place that cannot be committed to keeps the file it had.
    {
        const std::string tmp = (folder / "kept.tmp").string();
        Write(tmp, "new");
        Write(folder / "kept.bin", "old");
        std::error_code error;
        const bool ok = file_commit::Replace(tmp, (folder / "no-such-folder" / "kept.bin").string(), error);
        Check(!ok && bool(error), "a commit into a folder that is not there fails with its reason");
        Check(Read(folder / "kept.bin") == "old", "the file in its place is as it was");
        Check(fs::exists(tmp), "the written file is still there for the caller to remove");
    }

    // A written file that is not there commits nothing and leaves the place as it was.
    {
        Write(folder / "place.bin", "stays");
        std::error_code error;
        const bool ok = file_commit::Replace((folder / "missing.tmp").string(), (folder / "place.bin").string(), error);
        Check(!ok, "a commit of a file that is not there fails");
        Check(Read(folder / "place.bin") == "stays", "the place is as it was after that");
    }

    fs::remove_all(folder, ec);
    std::printf("file_commit_test: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
