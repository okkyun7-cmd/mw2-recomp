#pragma once
#include <cstdint>
#include <cstring>

// The file a recorded command stream is (stream.h, stream.cpp): a header,
// then records, each a head and a body of the head's length, the last an End
// with no body at the file's last byte. And whether a file is whole: a replay
// executes the records as it reads them, so a file that stops short is found
// out only after part of it has been drawn, with the renderer left inside a
// frame. The header says nothing of the file's length (its `frames` is the
// count asked for, not the count recorded), so the length is checked against
// the records: they must chain from the header to an End at the end.
//
// A recording stops short when the run that made it ended first:
// MW2_RUN_SECONDS before MW2_RECORD_STREAM_FRAMES swaps, at a tenth of the
// usual frame rate while it records.
namespace gpu::stream::format
{
    constexpr char kMagic[8] = { 'M', 'W', '2', 'S', 'T', 'R', 'M', '1' };
    enum Kind : uint32_t { kProcessor = 1, kHeap, kPages, kZeroPages, kCopy, kStart, kBatch, kEnd };
    // Which executable the addresses are of.
    struct Header { char magic[8]; uint32_t entryPoint, heapBase, imageBytes, frames; };
    struct RecordHead { uint32_t kind, bytes; };

    struct Extent
    {
        bool whole = false;
        const char* why = nullptr;      // when it is not whole
        uint64_t at = 0;                // the byte it stops being a recording at
        uint64_t records = 0, batches = 0;
    };

    // `length` is the file's, `read(offset, to, bytes)` reads that many bytes
    // of it from there and says whether it could. Only the heads are read.
    template <typename Read>
    Extent Measure(uint64_t length, Read&& read)
    {
        Extent extent;
        Header header{};
        if (length < sizeof header || !read(uint64_t(0), &header, sizeof header) ||
            std::memcmp(header.magic, kMagic, sizeof kMagic) != 0)
        {
            extent.why = "it is not a recorded command stream";
            return extent;
        }
        uint64_t at = sizeof header;
        for (;;)
        {
            extent.at = at;
            if (at == length)
            {
                extent.why = "it has no End record: the run that recorded it ended before the recording did";
                return extent;
            }
            RecordHead head{};
            if (length - at < sizeof head || !read(at, &head, sizeof head))
            {
                extent.why = "it ends inside a record's head";
                return extent;
            }
            if (head.kind < kProcessor || head.kind > kEnd)
            {
                extent.why = "it has a record of no known kind";
                return extent;
            }
            if (length - at - sizeof head < head.bytes)
            {
                extent.why = "it ends inside a record";
                return extent;
            }
            at += sizeof head + head.bytes;
            extent.records++;
            if (head.kind == kBatch) extent.batches++;
            if (head.kind != kEnd) continue;
            extent.at = at;
            if (head.bytes) extent.why = "its End record has a body";
            else if (at != length) extent.why = "it goes on after its End record";
            else extent.whole = true;
            return extent;
        }
    }
}
