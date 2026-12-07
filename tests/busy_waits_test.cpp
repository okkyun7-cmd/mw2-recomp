// A title's busy waits that sleep (runtime/busy_waits.h, runtime/jq_laps.h).
//
// Two things nothing on a desk shows: which devices a title's waits sleep on
// by default (waits::Pick: the class they were measured on, and no other
// until a switch says so), and how long a job worker that sleeps where it
// goes round its batches keeps a new batch waiting (jq::Laps: one sleep at
// most, however many batches it goes round). The second is held against a
// queue like the title's own -- first in, first out, a batch that cannot be
// finished put back at the tail (T_JQ_Run in runtime/title.h) -- with a
// clock of the test's, and beside the rule it replaced, which slept before
// every pop and kept a batch behind eight others waiting eight sleeps.
//
// And in which state the game is in: while it is away (the screen off, kept going for the others, away.h) nobody sees
// its frames, so every device sleeps in the waits the measured class does, and in front each is as it was (waits::Choose,
// against Black Ops' constants as title.h has them for a phone, Black Ops III's and Modern Warfare 3's).
#include "busy_waits.h"
#include "jq_laps.h"

#include <cstdio>
#include <deque>
#include <set>
#include <string>
#include <vector>

namespace
{
    int g_checks = 0, g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        g_checks++;
        if (ok) return;
        g_failures++;
        std::printf("FAIL: %s\n", what.c_str());
    }

    // ---- which devices ----------------------------------------------------------

    void DefaultsAreTheMeasuredClassAlone()
    {
        // Black Ops' yields: 100 us on the measured class, awake elsewhere.
        Check(waits::Pick(nullptr, true, 100, 0) == 100, "unset, the measured class of device has the title's sleep");
        Check(waits::Pick(nullptr, false, 100, 0) == 0, "unset, every other device is left awake");
        Check(waits::Pick("", false, 100, 0) == 0, "an empty switch is unset");
        Check(waits::Pick("", true, 100, 0) == 100, "an empty switch is unset on the measured class too");
        // A switch decides on any device, and 0 is a value.
        Check(waits::Pick("100", false, 100, 0) == 100, "a switch turns it on on a device it was not measured on");
        Check(waits::Pick("0", true, 100, 0) == 0, "MW2_...=0 turns it off on the measured class");
        Check(waits::Pick("250", true, 100, 0) == 250, "a switch's own number is taken");
        // Black Ops III's, which every phone has had: the same either way.
        Check(waits::Pick(nullptr, false, 100, 100) == 100 && waits::Pick(nullptr, true, 100, 100) == 100,
              "a title's wait that sleeps on every device is not changed by the class");
    }

    // ---- a game that is away ---------------------------------------------------

    // title.h's constants on a phone: Black Ops' polls, yields and job workers' laps sleep on the measured class and are awake elsewhere
    // (a Sleep(0) is the yield either way); Black Ops III's polls and yields sleep on every phone and its job workers never; Modern
    // Warfare 3 has none of them.
    const waits::Title kBlackOps{ { 100, 2, true, 200 }, { 0, 0, true, 0 } };
    const waits::Title kBlackOps3{ { 100, 2, false, 0 }, { 100, 2, false, 0 } };
    const waits::Title kNothing{};

    bool Same(const waits::Set& a, const waits::Set& b)
    {
        return a.yieldSleepUs == b.yieldSleepUs && a.pollYield == b.pollYield && a.sleep0 == b.sleep0 && a.jqWaitUs == b.jqWaitUs;
    }

    void AGameThatIsAwaySleepsOnEveryDevice()
    {
        const waits::Asked unset;
        const waits::Set sleeps{ 100, 2, true, 200 }, awake{ 0, 0, true, 0 };
        // Black Ops, the four states of (device of the measured class, game away).
        Check(Same(waits::Choose(unset, kBlackOps, false, false), awake), "in front on another device (an AYN Thor): awake, as it was");
        Check(Same(waits::Choose(unset, kBlackOps, false, true), sleeps), "away on that device: the measured class's sleeps");
        Check(Same(waits::Choose(unset, kBlackOps, true, false), sleeps), "in front on the measured class: asleep, as it was");
        Check(Same(waits::Choose(unset, kBlackOps, true, true), sleeps), "away on the measured class: the same");
        // A title whose waits are the same either way is not changed by the state.
        for (const bool small : { false, true })
        {
            Check(Same(waits::Choose(unset, kBlackOps3, small, true), waits::Choose(unset, kBlackOps3, small, false)),
                  "Black Ops III's waits are the same away as in front");
            Check(Same(waits::Choose(unset, kNothing, small, true), waits::Set{}), "a title with none of them has none away");
        }
        // A switch decides on any device and in either state, 0 included: a game that is away is not made to sleep against it.
        const waits::Asked allOff{ "0", "0", "0", "0" };
        for (const bool away : { false, true })
        {
            const waits::Set off = waits::Choose(allOff, kBlackOps, false, away);
            Check(off.yieldSleepUs == 0 && off.pollYield == 0 && !off.sleep0 && off.jqWaitUs == 0,
                  away ? "switches at 0 keep a game that is away awake" : "switches at 0 keep it awake in front");
            const waits::Asked own{ "50", "1", nullptr, "300" };
            const waits::Set mine = waits::Choose(own, kBlackOps, false, away);
            Check(mine.yieldSleepUs == 50 && mine.pollYield == 1 && mine.sleep0 && mine.jqWaitUs == 300,
                  "a switch's own numbers are the same away and in front; the title's Sleep(0) is left to it when no switch is given");
        }
        // Each wait is asked for by itself: one switch does not decide another's.
        const waits::Asked onlyYield{ "0", nullptr, nullptr, nullptr };
        const waits::Set mixed = waits::Choose(onlyYield, kBlackOps, false, true);
        Check(mixed.yieldSleepUs == 0 && mixed.pollYield == 2 && mixed.jqWaitUs == 200, "MW2_YIELD_SLEEP_US=0 leaves the polls and the job workers to the state");
    }

    // ---- a job worker going round ---------------------------------------------

    constexpr uint64_t kMicro = 1000;

    // The rule this replaced (the K56 contest's entry c3): after `laps` pops
    // in a row of a batch just had, a sleep before every next pop.
    class EveryPop
    {
    public:
        bool SleepDue(const jq::Rule& rule) const { return rule.waitNs != 0 && m_row >= rule.laps; }
        void Slept(uint64_t now) { m_popped = now; }
        void Took(const jq::Rule& rule, uint64_t bytes, uint64_t now)
        {
            const bool soon = now - m_popped <= rule.gapNs;
            m_popped = now;
            bool again = false;
            for (const uint64_t had : m_had) again |= had == bytes;
            if (!again) m_had[m_next++ % 8] = bytes;
            if (again && soon)
            {
                if (m_row < rule.laps) m_row++;
            }
            else m_row = 0;
        }

    private:
        uint64_t m_had[8]{};
        uint32_t m_next = 0, m_row = 0;
        uint64_t m_popped = 0;
    };

    // A worker's own loop over a queue like the title's.
    template <class Rule> struct Worker
    {
        jq::Rule rule;
        Rule laps;
        std::deque<uint64_t> queue;         // batches by their bytes' signature, the head first
        std::set<uint64_t> stuck;           // the ones that cannot be finished yet
        uint64_t now = 1'000'000'000;       // nanoseconds
        uint64_t popCost = 1 * kMicro;      // a pop, the batch's run and its way back
        uint64_t late = 60 * kMicro;        // what the system adds to a sleep
        uint64_t sleeps = 0, pops = 0;
        bool changing = false;              // a stuck batch comes back with other bytes
        struct Done
        {
            uint64_t batch, at, sleeps;
        };
        std::vector<Done> done;
        std::vector<uint64_t> poppedSinceSleep;

        // One turn: the sleep if one is due, then a pop. False: nothing queued.
        bool Turn()
        {
            if (laps.SleepDue(rule))
            {
                now += rule.waitNs + late;
                sleeps++;
                laps.Slept(now);
                poppedSinceSleep.clear();
            }
            if (queue.empty()) return false;
            uint64_t batch = queue.front();
            queue.pop_front();
            now += popCost;
            laps.Took(rule, batch, now);
            pops++;
            poppedSinceSleep.push_back(batch);
            if (stuck.count(batch))
            {
                if (changing)
                {
                    stuck.erase(batch);
                    batch += 1'000'000;
                    stuck.insert(batch);
                }
                queue.push_back(batch);
            }
            else done.push_back({ batch, now, sleeps });
            return true;
        }

        void Stick(uint32_t count)
        {
            for (uint32_t i = 0; i < count; i++)
            {
                queue.push_back(100 + i);
                stuck.insert(100 + i);
            }
        }
    };

    jq::Rule TheTitles()
    {
        jq::Rule rule;
        rule.waitNs = 200 * kMicro;
        return rule;
    }

    void WorkThatIsDoneNeverSleeps()
    {
        Worker<jq::Laps> worker;
        worker.rule = TheTitles();
        for (uint64_t batch = 1; batch <= 1000; batch++) worker.queue.push_back(batch);
        while (worker.Turn()) {}
        Check(worker.sleeps == 0 && worker.done.size() == 1000, "a thousand batches that are each done at once: no sleep");

        // The same eight jobs handed over every frame, each done when it is
        // popped: the worker has had their bytes before, but a frame lies
        // between two rounds of them, so it never goes round and never
        // sleeps.
        Worker<jq::Laps> frames;
        frames.rule = TheTitles();
        for (int frame = 0; frame < 100; frame++)
        {
            frames.now += 8'000 * kMicro;
            for (uint64_t batch = 1; batch <= 8; batch++) frames.queue.push_back(batch);
            while (frames.Turn()) {}
        }
        Check(frames.sleeps == 0 && frames.done.size() == 800, "the same eight jobs handed over every frame: no sleep");

        // The same with nothing between two rounds, which a title's frames
        // do not do: batches of bytes the worker has just had, coming within
        // microseconds, are what going round looks like, and the worker
        // sleeps among them -- once a round at most.
        Worker<jq::Laps> again;
        again.rule = TheTitles();
        bool onceARound = true;
        for (int round = 0; round < 100; round++)
        {
            for (uint64_t batch = 1; batch <= 8; batch++) again.queue.push_back(batch);
            const uint64_t before = again.sleeps;
            while (again.Turn()) {}
            onceARound &= again.sleeps - before <= 1;
        }
        Check(onceARound && again.done.size() == 800,
              "eight jobs of the same bytes handed over a hundred times on end wait one sleep a round at most");
    }

    void ItSleepsOnceALap()
    {
        for (uint32_t count = 1; count <= jq::Laps::kKept; count++)
        {
            Worker<jq::Laps> worker;
            worker.rule = TheTitles();
            worker.Stick(count);
            for (int turn = 0; turn < 400; turn++) worker.Turn();
            Check(worker.sleeps > 0, std::to_string(count) + " batches that cannot be finished: the worker sleeps");
            const uint64_t sleeps = worker.sleeps, pops = worker.pops;
            bool everyBatchEveryLap = true;
            for (int turn = 0; turn < 60 * int(count + 1); turn++)
            {
                const uint64_t before = worker.sleeps;
                // What the lap that ends at this turn's sleep popped.
                const std::vector<uint64_t> lap = worker.poppedSinceSleep;
                worker.Turn();
                if (worker.sleeps == before) continue;
                const std::set<uint64_t> had(lap.begin(), lap.end());
                everyBatchEveryLap &= had == worker.stuck;
            }
            const uint64_t slept = worker.sleeps - sleeps, popped = worker.pops - pops;
            Check(slept >= 59 && popped == slept * (count + 1),
                  std::to_string(count) + " batches: a sleep, then each of them and the first again, " +
                      std::to_string(popped) + " pops for " + std::to_string(slept) + " sleeps");
            Check(everyBatchEveryLap,
                  std::to_string(count) + " batches: each is popped between any two sleeps, so one that can be finished"
                                          " now is found a sleep later at most");
            // A worker that slept instead of spinning: in a second of its
            // clock, pops by the thousand and not by the million.
            Check(worker.pops * worker.popCost * 20 < worker.now - 1'000'000'000,
                  std::to_string(count) + " batches: the worker is asleep nineteen twentieths of the time");
        }
    }

    // A batch queued at any moment of the worker's going round -- before a
    // sleep, in the middle of a lap -- is popped after one sleep at most.
    template <class Rule> uint64_t MostSleepsBeforeHandOver(uint32_t count, bool knownBytes)
    {
        uint64_t most = 0;
        for (uint32_t phase = 0; phase < 4 * (count + 2); phase++)
        {
            Worker<Rule> worker;
            worker.rule = TheTitles();
            const uint64_t fresh = knownBytes ? 7 : 4242 + phase;
            if (knownBytes)
            {
                // The worker has had these bytes: the job is one handed over
                // every frame.
                worker.queue.push_back(fresh);
                worker.Turn();
            }
            worker.Stick(count);
            for (int turn = 0; turn < 300; turn++) worker.Turn();
            for (uint32_t turn = 0; turn < phase; turn++) worker.Turn();
            const uint64_t before = worker.sleeps;
            const size_t doneBefore = worker.done.size();
            worker.queue.push_back(fresh);
            for (int turn = 0; turn < 2000 && worker.done.size() == doneBefore; turn++) worker.Turn();
            if (worker.done.size() == doneBefore) return ~uint64_t(0);
            if (worker.done.back().sleeps - before > most) most = worker.done.back().sleeps - before;
        }
        return most;
    }

    void ABatchHandedOverWaitsOneSleepAtMost()
    {
        for (uint32_t count = 1; count <= jq::Laps::kKept; count++)
            for (const bool known : { false, true })
            {
                const uint64_t most = MostSleepsBeforeHandOver<jq::Laps>(count, known);
                Check(most <= 1, "a batch " + std::string(known ? "of bytes the worker has had " : "") + "queued behind " +
                                     std::to_string(count) + " the worker goes round is popped after one sleep at most, was " +
                                     std::to_string(most));
            }
        // The rule this replaced: a sleep before each batch before it, and
        // one more before its own pop.
        for (uint32_t count = 1; count <= jq::Laps::kKept; count++)
        {
            const uint64_t most = MostSleepsBeforeHandOver<EveryPop>(count, true);
            Check(most == count + 1, "a sleep before every pop kept a batch behind " + std::to_string(count) +
                                         " waiting " + std::to_string(count + 1) + " sleeps, was " + std::to_string(most));
        }
    }

    void WhatEndsTheRow()
    {
        // A batch that comes back changed is not one the worker goes round.
        Worker<jq::Laps> changing;
        changing.rule = TheTitles();
        changing.changing = true;
        changing.Stick(1);
        for (int turn = 0; turn < 1000; turn++) changing.Turn();
        Check(changing.sleeps == 0, "a batch that comes back with other bytes: no sleep");

        // One that takes longer than the gap is doing something.
        Worker<jq::Laps> slow;
        slow.rule = TheTitles();
        slow.popCost = 50 * kMicro;
        slow.Stick(2);
        for (int turn = 0; turn < 1000; turn++) slow.Turn();
        Check(slow.sleeps == 0, "batches that take 50 us each: no sleep");

        // More than the worker tells apart.
        Worker<jq::Laps> many;
        many.rule = TheTitles();
        many.Stick(jq::Laps::kKept + 1);
        for (int turn = 0; turn < 2000; turn++) many.Turn();
        Check(many.sleeps == 0, "nine batches that cannot be finished: no row, no sleep (as on the console)");

        // No sleep asked for.
        Worker<jq::Laps> off;
        off.Stick(1);
        for (int turn = 0; turn < 1000; turn++) off.Turn();
        Check(off.sleeps == 0, "a wait of 0: never a sleep");

        // A row is over the moment work comes, and begins again after it.
        Worker<jq::Laps> worker;
        worker.rule = TheTitles();
        worker.Stick(1);
        for (int turn = 0; turn < 100; turn++) worker.Turn();
        const uint64_t before = worker.sleeps;
        for (uint64_t batch = 1; batch <= 50; batch++) worker.queue.push_back(9000 + batch);
        while (worker.done.size() < 50) worker.Turn();
        Check(worker.sleeps - before <= 1, "fifty new batches behind one the worker goes round: one sleep at most before"
                                           " the first, none between them");
        for (int turn = 0; turn < 100; turn++) worker.Turn();
        Check(worker.sleeps - before > 5, "and it sleeps again once they are done");
    }
}

int main()
{
    DefaultsAreTheMeasuredClassAlone();
    AGameThatIsAwaySleepsOnEveryDevice();
    WorkThatIsDoneNeverSleeps();
    ItSleepsOnceALap();
    ABatchHandedOverWaitsOneSleepAtMost();
    WhatEndsTheRow();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
