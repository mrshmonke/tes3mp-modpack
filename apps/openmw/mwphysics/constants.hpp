#ifndef OPENMW_MWPHYSICS_CONSTANTS_H
#define OPENMW_MWPHYSICS_CONSTANTS_H

namespace MWPhysics
{
    static constexpr float sStepSizeUp = 34.0f;

    // Custom client addition: the local player's step height, raised while driving a vehicle
    float getPlayerStepSizeUp();
    void setPlayerStepSizeUp(float value);
    // Custom client addition: the steepest slope the local player walks on (degrees), raised while driving a vehicle.
    // The solver picks the limit for the actor it is working on with useSlopeLimitFor().
    void setPlayerMaxSlope(float degrees);
    void useSlopeLimitFor(bool isPlayer);
    float currentMaxSlopeCos();
    // Custom client addition: how deep the local player's vehicle wades. Water is treated as this much lower for the
    // player, so the driver walks on the bottom instead of swimming until the water is deeper than that.
    // Custom client addition: the local player is held in a seat on someone else's vehicle; physics leaves them alone
    void setPlayerPinned(bool pinned);
    bool getPlayerPinned();
    // Custom client addition: gravity multiplier for the local player (a vehicle's jump can be made snappier)
    void setPlayerGravity(float scale);
    float getPlayerGravity();
    void setPlayerWade(float depth);
    float getPlayerWade();
    static constexpr float sStepSizeDown = 62.0f;

    static constexpr float sMinStep = 10.0f; // hack to skip over tiny unwalkable slopes
    static constexpr float sMinStep2 = 20.0f; // hack to skip over shorter but longer/wider/further unwalkable slopes
    // whether to do the above stairstepping logic hacks to work around bad morrowind assets - disabling causes problems but improves performance
    static constexpr bool sDoExtraStairHacks = true;

    static constexpr float sGroundOffset = 1.0f;
    static constexpr float sMaxSlope = 49.0f;

    // Arbitrary number. To prevent infinite loops. They shouldn't happen but it's good to be prepared.
    static constexpr int sMaxIterations = 8;
    // Allows for more precise movement solving without getting stuck or snagging too easily.
    static constexpr float sCollisionMargin = 0.1f;
    // Allow for a small amount of penetration to prevent numerical precision issues from causing the "unstuck"ing code to run unnecessarily
    // Currently set to 0 because having the "unstuck"ing code run whenever possible prevents some glitchy snagging issues
    static constexpr float sAllowedPenetration = 0.0f;
}

#endif
