// What a draw that binds another pipeline sets again of the dynamic state
// (runtime/gpu/vulkan/bind_state.h): on a Mali the tests, the stencil
// reference and masks, culling and the depth bias, so that a driver that does
// not keep them across a bind -- the Mali-G57's on the Skyth K56 -- draws with
// the title's; elsewhere nothing more than before. Black Ops III's world on
// the K56 is the case: drawn where the weapon's stencil bit is clear, it was
// drawn nowhere.
#include "bind_state.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        if (ok) return;
        g_failures++;
        std::printf("FAILED: %s\n", what.c_str());
    }

    // State::Bound's members that the rule reads and writes, and the
    // RB_STENCILREFMASK the renderer last sent, as DrawInSlot keeps it.
    struct Bound
    {
        uint64_t pipeline = 0;
        bool viewportValid = false, scissorValid = false, recordValid = false;
        bool depthBiasValid = false, stencilValid = false, facesValid = false, depthTestsValid = false;
        uint32_t stencil = 0;
    };

    // A command buffer as a driver holds it: the stencil reference and masks
    // the next draw is tested with. One that does not keep them across a
    // bind leaves them undefined there.
    constexpr uint32_t kUndefined = 0xFFFFFFFF;
    struct Driver
    {
        bool keepsAcrossBind = true;
        uint32_t stencil = kUndefined;
        uint32_t binds = 0, stencilSets = 0;
        void Bind() { binds++; if (!keepsAcrossBind) stencil = kUndefined; }
        void SetStencil(uint32_t value) { stencilSets++; stencil = value; }
    };

    struct Draw
    {
        uint64_t pipeline;
        uint32_t stencil;   // the title's RB_STENCILREFMASK
        const char* what;
    };

    // Black Ops III's scene, in the order the K56 drew it: the weapon's depth
    // prepass writes 0x80 (ref 0x80, mask 0x80, write mask 0x80) with the
    // depth-only pipeline of its vertex program, which the world's prepass
    // shares (ref 0, mask 0x80, EQUAL); the world's colour draws bind their
    // own pipelines with the same stencil state.
    const std::vector<Draw> kScene = {
        { 1, 0x00808080, "the weapon's prepass" },
        { 1, 0x00008000, "the world's prepass" },
        { 2, 0x00008000, "the ground" },
        { 3, 0x00008000, "a wall" },
        { 3, 0x00008000, "a wall's next draw" },
        { 2, 0x00008000, "the ground again" },
    };

    // What each draw of `scene` is tested with, through the renderer's
    // caching (DrawInSlot: the bind, then the stencil sent where it differs
    // from what was last sent or is not known) and `driver`.
    std::vector<uint32_t> Make(const std::vector<Draw>& scene, Driver& driver, bool setAgain)
    {
        Bound bound;
        std::vector<uint32_t> made;
        for (const Draw& draw : scene)
        {
            if (vk::bind_state::Bind(bound, draw.pipeline, setAgain)) driver.Bind();
            if (!bound.stencilValid || bound.stencil != draw.stencil)
            {
                driver.SetStencil(draw.stencil);
                bound.stencil = draw.stencil;
                bound.stencilValid = true;
            }
            made.push_back(driver.stencil);
        }
        return made;
    }
}

namespace
{
    // A draw as the recorder sends it (DrawOp's call operator), in that order: another
    // call before it (`settled`: SettleGatheredDraws); its pipeline; set 2
    // where it goes first; the tests; set 2 where it goes after them; and
    // whether the draw is left out after all that.
    struct Sent
    {
        bool pipeline, setsFirst, tests, setsAfter, leftOut, settled;
        const char* what;
    };

    // The K56's driver (r41p0) as far as the runs say: a draw is made with
    // the tests it was sent only where they came since the draw before it,
    // after the last pipeline bound and in the same rendering instance. A
    // bind of set 2 after them takes nothing away.
    struct TestsDriver
    {
        bool fresh = false;
        void Bind() { fresh = false; }
        void Other() { fresh = false; }
        void Tests() { fresh = true; }
        bool Draw() { const bool right = fresh; fresh = false; return right; }
    };

    // Whether each draw of `pass` that is made is drawn with the title's
    // tests, sent as the recorder sends them; `again`: how many were sent
    // the tests again.
    std::vector<bool> Record(const std::vector<Sent>& pass, bool atDraws, uint32_t& again)
    {
        vk::bind_state::Since since;
        TestsDriver driver;
        std::vector<bool> right;
        again = 0;
        since.Begin();
        for (const Sent& op : pass)
        {
            if (op.settled) { driver.Other(); since.Bound(); }
            if (op.pipeline) { driver.Bind(); since.Bound(); }
            if (op.tests) { driver.Tests(); since.Tests(); }
            if (op.leftOut) continue;
            if (since.Owed(atDraws))
            {
                driver.Tests();
                since.Tests();
                again++;
            }
            right.push_back(driver.Draw());
            since.Drawn();
        }
        return right;
    }
}

int main()
{
    using namespace vk::bind_state;

    // A Mali alone sets the state again, unless MW2_STATE_AFTER_BIND=0; no
    // switch turns it on elsewhere: an Adreno (Qualcomm's driver and Turnip
    // both report 0x5143) and every other vendor keep the commands as they were.
    Check(SetAgain(0x13B5, false), "a Mali (Arm) sets it again");
    Check(!SetAgain(0x13B5, true), "a Mali with MW2_STATE_AFTER_BIND=0 leaves the commands as they were");
    for (const uint32_t other : { 0x5143u, 0x10DEu, 0x1002u, 0x8086u, 0x1010u, 0x144Du, 0x106Bu, 0x10005u })
        for (const bool switchedOff : { false, true })
            Check(!SetAgain(other, switchedOff), "vendor " + std::to_string(other) +
                  (switchedOff ? " with" : " without") + " the switch leaves the commands as they were");

    // The same pipeline again is no bind, and forgets nothing on any device.
    for (const bool setAgain : { false, true })
    {
        Bound bound;
        bound.pipeline = 7;
        bound.viewportValid = bound.scissorValid = bound.recordValid = true;
        bound.depthBiasValid = bound.stencilValid = bound.facesValid = bound.depthTestsValid = true;
        Check(!Bind(bound, uint64_t(7), setAgain), "the pipeline bound is not bound again");
        Check(bound.depthBiasValid && bound.stencilValid && bound.facesValid && bound.depthTestsValid,
              "nothing is forgotten without a bind");
    }

    // Another pipeline: bound, and on a Mali the four set again by its draw.
    for (const bool setAgain : { false, true })
    {
        Bound bound;
        bound.pipeline = 7;
        bound.viewportValid = bound.scissorValid = bound.recordValid = true;
        bound.depthBiasValid = bound.stencilValid = bound.facesValid = bound.depthTestsValid = true;
        Check(Bind(bound, uint64_t(8), setAgain), "another pipeline is bound");
        Check(bound.pipeline == 8, "and is what is bound after");
        const bool kept = bound.depthBiasValid && bound.stencilValid && bound.facesValid && bound.depthTestsValid;
        const bool forgotten = !bound.depthBiasValid && !bound.stencilValid && !bound.facesValid &&
                               !bound.depthTestsValid;
        Check(setAgain ? forgotten : kept, setAgain ? "the tests, stencil, culling and bias are set again"
                                                    : "elsewhere they stand across the bind");
        Check(bound.viewportValid && bound.scissorValid && bound.recordValid,
              "the viewport, the scissor and the record stand either way");
    }

    // A driver that keeps the state across a bind (an Adreno, a desktop
    // GPU): the title's state at every draw, and with the rule off the same
    // commands as before it -- the stencil sent where it changes, twice.
    {
        Driver driver;
        const std::vector<uint32_t> made = Make(kScene, driver, false);
        for (size_t i = 0; i < kScene.size(); i++)
            Check(made[i] == kScene[i].stencil, std::string(kScene[i].what) + " drawn with the title's stencil");
        Check(driver.stencilSets == 2, "the stencil sent only where it changes");
        Check(driver.binds == 4, "a bind at each change of pipeline");
    }

    // The K56's driver, which does not keep it, without the rule: the
    // world's colour draws are tested with what the bind left, which is how
    // Black Ops III's map went missing.
    {
        Driver driver{ false };
        const std::vector<uint32_t> made = Make(kScene, driver, false);
        Check(made[0] == kScene[0].stencil && made[1] == kScene[1].stencil,
              "the prepasses are drawn as they were asked to be");
        Check(made[2] == kUndefined && made[3] == kUndefined && made[5] == kUndefined,
              "without the rule the world's draws after a bind are not the title's");
    }

    // The same driver with the rule: every draw with the title's state.
    {
        Driver driver{ false };
        const std::vector<uint32_t> made = Make(kScene, driver, true);
        for (size_t i = 0; i < kScene.size(); i++)
            Check(made[i] == kScene[i].stencil, std::string(kScene[i].what) + " drawn with the title's stencil");
        Check(driver.stencilSets == 5, "the stencil sent at each change and after each bind");
    }

    // Every hardware draw. A Mali's alone, as the bind's rule is, and off
    // where that is off; the switch's 0 turns it off, 2 and 3 send more.
    Check(AtDraws(true, 1) == 1, "where a bind's state is set again no hardware draw is made without the tests");
    Check(AtDraws(true, 0) == 0, "MW2_STATE_AT_DRAWS=0 leaves a draw that sets none without");
    Check(AtDraws(true, 2) == 2 && AtDraws(true, 3) == 3 && AtDraws(true, 9) == 3, "2 and 3 are the forms that send more");
    for (const uint32_t asked : { 0u, 1u, 2u, 3u })
        Check(AtDraws(false, asked) == 0, "and nothing turns it on elsewhere");

    // The Bog's lit pass as the K56 was sent it: the grass's pipeline bound
    // with the state after it; the rest of the grass, whose indices began
    // another chunk, sent nothing; a draw that binds set 2 alone, for its
    // float constants; one that binds set 2 before its tests; one that sends
    // its tests and binds set 2 after them; a draw that sends its state and
    // is not made (the K56 contest's renderer leaves some of the prepass's
    // out), before one that sends nothing; and one that sends nothing after
    // another call (a rendering instance begun).
    {
        const std::vector<Sent> pass = {
            { true, false, true, false, false, false, "the grass's first half" },
            { false, false, false, false, false, false, "the grass's second half, sent nothing" },
            { false, false, false, true, false, false, "a draw that binds set 2 alone" },
            { false, true, true, false, false, false, "a draw that binds set 2 before its tests" },
            { false, false, true, true, false, false, "a draw that binds set 2 after its tests" },
            { true, false, true, false, true, false, "a draw left out, its state sent" },
            { false, false, false, false, false, false, "the draw after it, sent nothing" },
            { true, false, true, false, true, false, "another left out" },
            { false, false, false, false, false, true, "a draw sent nothing after another call" },
        };
        // The K56's driver without the rule: the cut-off half, the draw that
        // binds the set alone and the one after another call are not drawn
        // with the title's tests.
        uint32_t again = 0;
        const std::vector<bool> without = Record(pass, false, again);
        Check(without == std::vector<bool>({ true, false, false, true, true, true, false }),
              "without the rule a draw sent no tests since the draw before is not drawn with the title's");
        Check(again == 0, "and nothing is sent again");
        // With it every draw is, and the tests go again only to the draws owed
        // them: not to one that sent its own, nor after a draw left out whose
        // tests still stand.
        const std::vector<bool> with = Record(pass, true, again);
        Check(with == std::vector<bool>(7, true), "with the rule every hardware draw is drawn with the title's tests");
        Check(again == 3, "the tests are sent again to the three draws owed them, and to no other");
    }

    // A command buffer's first draw sends its own tests; one that could not
    // (no draw has said what they are) is sent nothing it was never given.
    {
        Since since;
        Check(!since.Owed(true), "nothing is owed before the command buffer was sent the tests once");
        since.Tests();
        since.Drawn();
        Check(since.Owed(true) && !since.Owed(false), "after a draw the next is owed them, where the rule is on");
        since.Begin();
        Check(!since.Owed(true), "and another command buffer begins with nothing known");
    }

    // Where the rule is off -- every chip but a Mali, whatever MW2_STATE_AT_DRAWS asks -- no command is added to a
    // stream: 50,000 draws made as a recorder makes them (a pipeline bound now and then, tests sent by some, another
    // call between, a draw left out, most sent nothing: a fixed pseudo-random mix, the same on every run) are sent
    // the tests again to none, and the draws made are what the stream says and nothing more.
    {
        std::vector<Sent> stream;
        uint32_t seed = 20261206;
        const auto next = [&seed] { seed = seed * 1664525u + 1013904223u; return seed >> 16; };
        for (uint32_t i = 0; i < 50000; i++)
        {
            const uint32_t r = next();
            stream.push_back({ (r & 7) == 0, (r & 8) != 0, (r & 48) == 0, (r & 64) != 0, (r % 29) == 0, (r % 31) == 0, "a draw" });
        }
        uint32_t again = 0;
        const std::vector<bool> plain = Record(stream, false, again);
        Check(again == 0, "a stream is sent no tests again where the rule is off");
        for (const uint32_t asked : { 0u, 1u, 2u, 3u, 9u })
        {
            const bool on = AtDraws(false, asked) != 0;
            uint32_t sent = 0;
            const std::vector<bool> made = Record(stream, on, sent);
            Check(!on && sent == 0 && made == plain, "a chip that is not a Mali is sent no command more, whatever the switch says");
        }
        // On a Mali the same stream is sent them, and every draw after the command buffer's first tests is drawn with
        // the title's, as the rule is for.
        const std::vector<bool> with = Record(stream, true, again);
        bool known = false, allRight = true;
        size_t made = 0;
        for (const Sent& op : stream)
        {
            if (op.tests) known = true;
            if (op.leftOut) continue;
            if (known && !with[made]) allRight = false;
            made++;
        }
        Check(allRight && with.size() == made && again > 0, "on a Mali every draw after the first tests is drawn with the title's tests");
    }

    if (g_failures)
    {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("bind state: all checks passed\n");
    return 0;
}
