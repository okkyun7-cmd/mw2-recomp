// A recorded command stream is played only when it is whole
// (runtime/gpu/stream_format.h): its records chain from the header to an End
// record at the file's last byte. One that stops short was replayed up to
// where it stopped (4 December 2026: a recording of 900 frames whose run
// ended after 651, replayed seven times on an RTX 5080 before the driver
// stopped making devices); now nothing of it is.
#include "gpu/stream_format.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace format = gpu::stream::format;

namespace
{
    int g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        if (ok) return;
        g_failures++;
        std::printf("FAILED: %s\n", what.c_str());
    }

    void Append(std::vector<uint8_t>& file, const void* bytes, size_t size)
    {
        const uint8_t* from = static_cast<const uint8_t*>(bytes);
        file.insert(file.end(), from, from + size);
    }

    void Record(std::vector<uint8_t>& file, uint32_t kind, uint32_t bytes)
    {
        const format::RecordHead head{ kind, bytes };
        Append(file, &head, sizeof head);
        file.insert(file.end(), bytes, uint8_t(0xA5));
    }

    std::vector<uint8_t> Header()
    {
        std::vector<uint8_t> file;
        format::Header header{};
        std::memcpy(header.magic, format::kMagic, sizeof format::kMagic);
        header.frames = 900;
        Append(file, &header, sizeof header);
        return file;
    }

    // What a recording holds: the processor, memory as it stood, the start,
    // then batches with the pages that changed before each, and the End.
    std::vector<uint8_t> Recording(uint32_t batches)
    {
        std::vector<uint8_t> file = Header();
        Record(file, format::kProcessor, 96);
        Record(file, format::kHeap, 12);
        Record(file, format::kPages, 8 + 4096);
        Record(file, format::kZeroPages, 8);
        Record(file, format::kStart, 0);
        for (uint32_t batch = 0; batch < batches; batch++)
        {
            Record(file, format::kPages, 8 + 2 * 4096);
            Record(file, format::kCopy, 40);
            Record(file, format::kBatch, 20);
        }
        Record(file, format::kEnd, 0);
        return file;
    }

    // As the replay measures a file: how much of it there is, and reads that
    // fail past its end.
    format::Extent Measure(const std::vector<uint8_t>& file, uint64_t length)
    {
        uint64_t reads = 0;
        const format::Extent extent = format::Measure(length, [&](uint64_t at, void* to, size_t bytes) {
            reads++;
            if (at + bytes > length) return false;
            std::memcpy(to, file.data() + at, bytes);
            return true;
        });
        // Only the heads: a recording is gigabytes.
        Check(reads <= extent.records + 2, "no more is read than the header and each record's head");
        return extent;
    }
}

int main()
{
    const std::vector<uint8_t> whole = Recording(3);
    const format::Extent all = Measure(whole, whole.size());
    Check(all.whole && !all.why, "a recording that ends with its End record is whole");
    Check(all.records == 5 + 3 * 3 + 1 && all.batches == 3 && all.at == whole.size(),
          "its records and batches are counted, to the file's end");
    Check(Measure(Recording(0), Recording(0).size()).whole, "a recording of no batches is whole too");

    // The trigger: a file cut anywhere before its end, at a record's edge or
    // inside one, is not whole, and says where it stops.
    uint32_t refused = 0, atAnEdge = 0;
    for (uint64_t length = 0; length < whole.size(); length++)
    {
        const format::Extent cut = Measure(whole, length);
        if (!cut.whole && cut.why && cut.at <= length) refused++;
        if (cut.why && std::strstr(cut.why, "no End record")) atAnEdge++;
    }
    Check(refused == whole.size(), "a recording cut short at any byte is refused");
    // After the header and after each record but the End.
    Check(atAnEdge == all.records, "one cut at a record's edge is told as a run that ended before the recording did");

    {
        const format::Extent header = Measure(whole, sizeof(format::Header));
        Check(!header.whole && header.records == 0, "a header alone is not a recording");
        const format::Extent inHead = Measure(whole, sizeof(format::Header) + 3);
        Check(!inHead.whole && std::strstr(inHead.why, "head"), "a file that ends inside a record's head says so");
        const format::Extent inBody = Measure(whole, sizeof(format::Header) + sizeof(format::RecordHead) + 10);
        Check(!inBody.whole && std::strstr(inBody.why, "inside a record") && inBody.records == 0,
              "a file that ends inside a record's body says so, and does not count that record");
    }

    {
        std::vector<uint8_t> longer = whole;
        longer.push_back(0);
        Check(!Measure(longer, longer.size()).whole, "bytes after the End record: not whole");
        std::vector<uint8_t> twice = whole;
        Record(twice, format::kEnd, 0);
        Check(!Measure(twice, twice.size()).whole, "a second End record: not whole");
    }
    {
        std::vector<uint8_t> body = Header();
        Record(body, format::kStart, 0);
        Record(body, format::kEnd, 4);
        Check(!Measure(body, body.size()).whole, "an End record with a body: not whole");
    }
    for (uint32_t kind : { 0u, uint32_t(format::kEnd) + 1, 0xFFFFFFFFu })
    {
        std::vector<uint8_t> unknown = Header();
        Record(unknown, format::kStart, 0);
        Record(unknown, kind, 0);
        Record(unknown, format::kEnd, 0);
        const format::Extent extent = Measure(unknown, unknown.size());
        Check(!extent.whole && extent.records == 1, "a record of no known kind: not whole, and nothing after it is read");
    }
    {
        // A record whose length runs past four gigabytes of file that is not there.
        std::vector<uint8_t> huge = Header();
        const format::RecordHead head{ format::kPages, 0xFFFFFFFFu };
        Append(huge, &head, sizeof head);
        Check(!Measure(huge, huge.size()).whole, "a record longer than the file: not whole");
    }
    {
        std::vector<uint8_t> other = whole;
        other[7] = '2';
        const format::Extent extent = Measure(other, other.size());
        Check(!extent.whole && extent.records == 0, "another magic: not a recorded command stream");
        Check(!Measure(whole, 0).whole && !Measure(whole, 5).whole, "an empty file and a short one are not either");
    }

    if (g_failures) std::printf("%d failures\n", g_failures);
    else std::printf("stream format: all checks passed\n");
    return g_failures ? 1 : 0;
}
