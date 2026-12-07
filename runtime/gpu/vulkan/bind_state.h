#pragma once
// What a draw that binds another pipeline sets again of the dynamic state the
// command buffer was given: the rule alone, with no device in it
// (tests/bind_state_test.cpp); renderer_draw.cpp DrawInSlot applies it.
//
// A draw queues only the dynamic state that differs from what the command
// buffer was last told (State::Bound), and Vulkan keeps that state across a
// bind of a pipeline that declares it dynamic, which every pipeline of the
// renderer does. A Mali-G57's driver (r41p0, Skyth K56) does not keep all of
// it. Black Ops III masks its world with the stencil: the weapon's depth
// prepass writes 0x80, and the world is drawn where that bit is clear
// (RB_STENCILREFMASK 00008000, EQUAL). On the K56 the whole world failed the
// test -- sky, the far mountain and the flat water plane behind the weapon --
// with nothing wrong in the stencil itself: the map came back, the weapon in
// front of it, with all of this state sent again at every draw, after every
// bind, and with the depth and stencil tests alone (test enables, compare
// operations, stencil operations) sent again after every bind. The stencil
// reference and masks alone after every bind, or all of it at the start of
// every rendering instance instead, left it broken. The rule is a Mali's
// alone: MW2_STATE_AFTER_BIND=0 turns it off there, and nothing turns it on
// elsewhere, so an Adreno's commands (Qualcomm's driver or Turnip, both
// vendor 0x5143) and every other chip's are what they were.
//
// Arm's errata notice for application developers (SDEN-3735689) has it as
// 3809538, "Dynamic render state incorrectly inherited on pipeline change",
// in its drivers r38p0 to r44p0: where the draw before a bind used the depth
// test, the depth write, the compare operation, the stencil test, the stencil
// operations, the stencil write mask or the culling dynamically, the draw
// after the bind is not made with the values set, and setting them again
// after the bind is the notice's own way round it. Modern Warfare 2's fences,
// grass and leaves were that loss on a Galaxy A35 (Mali-G68, r38p1;
// mw2-recomp #2) and are on the K56 without the rule: the title's depth
// prepass draws its solid surfaces and then its cutouts, the colour masked,
// under the same tests, and the driver wrote the cutouts' depth as it had the
// solid draws', where their pixel program discards as well, so nothing behind
// a fence's cells could be drawn. The driver self-test asks the driver in use
// (selftest.cpp, the report's `bind=`): the K56's r41p0 and Unisoc's r40p0
// lose the cutout with the tests left as they were and keep it with them set
// again; Unisoc's r49p1 keeps both.
#include <cstdint>

namespace vk::bind_state
{
    constexpr uint32_t kArm = 0x13B5;

    // Whether a draw that binds a pipeline sets the state again: on a device
    // of Arm's (a Mali) unless `switchedOff` (MW2_STATE_AFTER_BIND=0), and
    // never on any other, whatever the switch says.
    constexpr bool SetAgain(uint32_t vendorID, bool switchedOff) { return vendorID == kArm && !switchedOff; }

    // Whether `pipeline` has to be bound for the next draw. Where it does and
    // `setAgain`, what that draw sets again is forgotten: the depth and
    // stencil tests, the stencil reference and masks, culling and winding, and
    // the depth bias. The viewport, the scissor, the record, the index buffer
    // and the pixel constants stand. `Bound` is State::Bound's shape.
    template <class Bound, class Pipeline>
    constexpr bool Bind(Bound& bound, Pipeline pipeline, bool setAgain)
    {
        if (bound.pipeline == pipeline) return false;
        bound.pipeline = pipeline;
        if (setAgain)
            bound.depthTestsValid = bound.stencilValid = bound.facesValid = bound.depthBiasValid = false;
        return true;
    }

    // Every hardware draw. The rule above covers a pipeline's bind, and the
    // same driver does the same to any draw that was not sent the depth tests
    // since the draw before it: where its program discards, its depth is
    // written all the same, as though the program discarded nothing. A cutout
    // drawn so before what lies behind it leaves the clear colour there: a
    // card of grass is a black triangle with its blades drawn in it.
    //
    // Such a draw is one that binds set 2 alone (its float constants) within
    // a pipeline's draws, and one made straight after a draw with nothing
    // sent between the two, which a run of the title's draws becomes when it
    // is cut in two: the index stream's chunk ends inside it (every 262,144
    // indices, two or three times a frame and at another draw each frame),
    // another call was recorded between two of its draws, or a draw skipped
    // after its indices were written left a gap. The K56's driver (r41p0)
    // says so itself (selftest.cpp, the report's `bind=`): a cutout's second
    // draw straight after its first is lost, and lost with the sets bound
    // again between the two; with the culling or the tests sent again
    // between them it is kept. Arm's notice 3809538 is about a pipeline's
    // change, and there is none between these two.
    //
    // Call of Duty 4's The Bog on the K56: where the cut fell inside the
    // grass that the lit pass begins with, the cards of the second half were
    // black triangles for as long as the cut stayed in that run, one to six
    // frames, and where it fell inside the depth prepass's cutouts the palm
    // crowns had black specks: the black patches of a frame or a few. What
    // was replayed and played with and without the rule, and what it showed:
    // rendering.md, "A draw".
    //
    // So on a Mali no hardware draw is made without the tests sent since the
    // draw before it: the recorder keeps what the command buffer was sent
    // (Since) and sends a draw that is owed them the tests again, as they
    // were last sent. MW2_STATE_AT_DRAWS=0 turns that off there, as
    // MW2_STATE_AFTER_BIND=0 does, and nothing turns it on elsewhere; 2 sends
    // the culling, the depth bias and the stencil reference and masks with
    // them, 3 binds the pipeline again before those, for telling what a
    // driver needs: the K56's frames are the same with 1, 2 and 3.
    constexpr uint32_t AtDraws(bool setAgain, uint32_t asked) { return setAgain ? (asked < 3 ? asked : 3) : 0; }

    // What a command buffer was sent since its last hardware draw, as the
    // recorder sends it (DrawOp's call operator, renderer_draw.cpp): whether
    // the tests came, after any bind of a pipeline, and whether it was sent
    // them at all -- they are sent again as they were last sent, and a command
    // buffer's first draw sends its own.
    struct Since
    {
        bool tests = false, known = false;
        // Another command buffer.
        constexpr void Begin() { tests = known = false; }
        // A pipeline bound; a hardware draw made.
        constexpr void Bound() { tests = false; }
        constexpr void Drawn() { tests = false; }
        constexpr void Tests() { tests = known = true; }
        // Whether a hardware draw made now is sent the tests first.
        constexpr bool Owed(bool atDraws) const { return atDraws && known && !tests; }
    };
}
