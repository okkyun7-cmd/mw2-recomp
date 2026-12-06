#pragma once
// When a job worker that goes round batches it can do nothing for sleeps
// (jq_wait.cpp; Black Ops' job system, T_JQ_Run in title.h).
//
// The title's worker pops a batch, runs it (or, for one that waits for a
// counter, looks at the counter at most once a millisecond), puts it back
// at its queue's tail when it is not finished, and pops again, with no
// system call between: while the only batches queued are ones it cannot
// finish it goes round them as fast as the processor will.
//
// A worker that keeps popping batches it has just had, as they were and
// within microseconds of one another, is going round (Rule::laps such pops
// in a row). From then on it sleeps once a lap: it pops on without a sleep
// until a batch comes round that it has already popped since its last
// sleep -- so every batch that was queued when it woke has been popped,
// the queue being first in, first out -- and sleeps Rule::waitNs before
// the pop after that one. A batch that is another, or changed, or that
// took time, ends the row and with it the sleeps.
//
// What that bounds: between the moment a batch is queued and the moment
// this worker pops it, the worker begins at most one sleep it would not
// have had (tests/jq_wait_test.cpp, against a queue like the title's). The
// entry this came from slept before every pop of a row, so a batch queued
// behind eight the worker could not finish waited eight sleeps.
//
// No clock and no guest in here: times are a steady clock's nanoseconds,
// a batch is the signature of its bytes (never 0).
#include <cstdint>

namespace jq
{
    struct Rule
    {
        uint64_t waitNs = 0;        // the sleep, once a lap; 0 never
        uint32_t laps = 4;          // pops of a batch just had, in a row, before the first sleep (1 at least)
        uint64_t gapNs = 20'000;    // a pop this soon after the one before did nothing between
    };

    // What a worker thread has of its last pops.
    class Laps
    {
    public:
        // Before a pop: whether the worker sleeps Rule::waitNs first. It
        // then says Slept, with the time after the sleep.
        bool SleepDue(const Rule& rule) const { return rule.waitNs != 0 && m_due; }

        void Slept(uint64_t now)
        {
            m_due = false;
            // The sleep is not the batch's time.
            m_popped = now;
            NewLap();
        }

        struct Popped
        {
            bool again = false;     // a batch among the last ones popped, as it was
            bool soon = false;      // within the gap of the pop before
        };
        // After a pop that took a batch. (One that took nothing says
        // nothing of the batches: the title's own wait follows it.)
        Popped Took(const Rule& rule, uint64_t bytes, uint64_t now)
        {
            Popped popped;
            popped.soon = now - m_popped <= rule.gapNs;
            m_popped = now;
            uint32_t at = kKept;
            for (uint32_t i = 0; i < kKept; i++)
                if (m_had[i] == bytes) at = i;
            popped.again = at != kKept;
            if (!popped.again)
            {
                at = m_next++ % kKept;
                m_had[at] = bytes;
            }
            if (popped.again && popped.soon)
            {
                if (m_row < rule.laps) m_row++;
            }
            else m_row = 0;
            if (m_row < rule.laps)
            {
                m_due = false;
                NewLap();
            }
            // Going round. A batch this lap has had already: the lap is
            // whole, every batch queued before it began has been popped.
            else if (m_inLap[at]) m_due = true;
            else m_inLap[at] = true;
            return popped;
        }

        // How many distinct batches a worker is told apart by: one that goes
        // round more than these never has a row, and never sleeps.
        static constexpr uint32_t kKept = 8;

    private:
        void NewLap()
        {
            for (bool& had : m_inLap) had = false;
        }

        uint64_t m_had[kKept]{};        // the last batches popped, by their bytes
        bool m_inLap[kKept]{};          // ... popped since the last sleep, while going round
        uint32_t m_next = 0;
        uint32_t m_row = 0;             // pops of a batch just had, in a row
        uint64_t m_popped = 0;
        bool m_due = false;
    };
}
