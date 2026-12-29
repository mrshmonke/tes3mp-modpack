#ifndef OPENMW_MWMP_CUSTOMCLIENT_HPP
#define OPENMW_MWMP_CUSTOMCLIENT_HPP

/*
    Custom client additions (Morrowind Multiplayer)

    Everything the custom client can do beyond the stock TES3MP 0.8.1 client is driven by console
    commands that start with "mm ". The server sends them the usual way (logicHandler.RunConsoleCommandOnPlayer),
    so the network protocol and the server program are unchanged. A stock client can't compile them and
    ignores them; this client runs them itself and echoes each one back, which tells the server it has the
    custom client and clears the server's queue of expected console commands.

    Commands (numbers are game units, names may contain spaces and come last):
      mm caps                                               answered with the chat command "/mmcaps <feature level>" (2 = seat,
                                                            eye, rider, jump, gun, shake, impact; 3 = bar, drunk); older builds
                                                            only echo it
      mm hello v1                                           capability check: only answered by this client
      mm drive <model> <scale> <distance> <height> <speed> <boost> <step> [stride] [lookdown]
                                                            stride = walk speed at playback 1 (0 = from the model),
                                                            lookdown = starting pitch in degrees (default 12)
                                                            vehicle mode for the driver: chase camera, own vehicle
                                                            drawn and animated, body hidden, vehicle speed and step
      mm gunner <distance> <height> <driver name>           vehicle camera that follows the named driver
      mm fire <x y z> [<x y z> ...]                         where projectiles leave the vehicle, relative to it
                                                            (x right, y forward, z up); several alternate
      mm anim <group>                                       play an animation once on the drawn vehicle
      mm model <path> [group]                               swap the driven vehicle's model only (camera, rise, fire, shot
                                                            stay); with a group, play it once from its first frame
    Keys: End in a vehicle sends the chat command /eject; more with mm key.
      mm tilt <length> <width>                              drawn vehicle pitches and rolls to the ground (0 = level)
      mm hover <height> [bob]                               drawn vehicle floats above the driver's feet, bobbing
      mm auto <shots per second>                            holding attack keeps firing (0 = one shot per click)
      mm topspeed <units/s>                                 driver's ground speed whatever their own Speed (boost still multiplies; 0 = off)
      mm chaingun <rounds/s> <dmg min> <dmg max> <range> <spread deg> <loop sound|-> <anim group|-> [report 0|1]
                                                            (feature level 4) for the seat with the mm fire points: while attack is
                                                            held no weapon swing; instant rounds from the fire points to the
                                                            crosshair, tracer streak, muzzle flash and sparks, damage through the
                                                            normal attack path. report 1: the client sends /mmgun 1 and /mmgun 0
                                                            when firing starts and stops. mm chaingun off
      mm chaingunfor <refId prefix> <rounds/s> <range> <loop sound|-> <x y z muzzle>
                                                            how another player's vehicle of that kind fires (mm chaingunfor off)
      mm chaingunfire 1|0 <driver name>|<aimer name>        that vehicle's chaingun is firing: tracers along the aimer's facing
      mm key <key name> [chat command]                      in the vehicle that key sends the chat command (SDL key names)
      mm surge <speed mult> <jump mult> <seconds>           timed burst on the vehicle's speed and the driver's jump
      mm armed 0|1                                          0 = this seat has no weapon: nothing readied, clicks do nothing
      mm slope <degrees>                                    steepest ground the driven vehicle walks on (game default 49)
      mm mend                                               fill health to its fortified maximum (send before removing a
                                                            vehicle's Fortify Health armour so a hurt driver survives)
      mm climb <height> [refId ...]  (refIds = never climb onto these)
      mm climb <height>                                     blocked by a wall, house or rock up to this tall, the driven
                                                            vehicle steps onto it (0 = off)
      mm handling car <accel> <turn deg/s>                  keys are throttle (with momentum) and steering, mouse looks around
      mm handling hover <accel> <lean deg>                  strafing with glide, leaning into moves; mm handling walk = default
      mm turret <node name> [gunner name]                   that node of the drawn vehicle turns to the gunner's facing
      mm seat <x> <y> <z>                                   (after mm gunner) hold this player at this spot on the driver's
                                                            vehicle, x right, y forward, z up from the driver's feet
      mm eye <x> <y> <z>                                    (after mm gunner <0> ...) first-person view from this spot on
                                                            the vehicle; mouse looks around, shots go to the crosshair
      mm rider <x> <y> <z> <rider>|<driver>                 draw another player held at this spot on the driver's vehicle
      mm rider off [rider]                                  stop that (no name = all)
      mm gun <refId> <rate> [recoil deg] [shot speed] [scale] on foot, with this weapon readied: its attack animation runs
                                                            <rate> times faster (a shot on every click), each shot kicks
                                                            the view up by <recoil>, bolts fly at <shot speed>, drawn at
                                                            <scale>. Several guns can be set
      mm gun off [refId]                                    forget one gun, or all
      mm pose <spec> [player name]                          hold a pose on a player's body (no name = this player), on top
                                                            of the playing animation. spec = bones separated by ";", each
                                                            Bone_Name:rx:ry:rz[:tx:ty:tz] (underscores for spaces, degrees
                                                            in the bone's own frame, then a shift in its parent's frame),
                                                            e.g. Bip01:0:0:0:0:0:-28;Bip01_L_Thigh:0:0:-80
                                                            This player's own pose ends when they move, and the client
                                                            then sends the chat command "/mmstand"
      mm pose off [player name]                             end it (no name = every pose)
      mm boostfx <sound id or -> <Node_Prefix> <scale> [...] thruster flames on the driven vehicle: nodes whose names start
                                                            with the prefix (underscores for spaces) are drawn at <scale>
                                                            with a flicker while boosting, surging or in the air, and at
                                                            their own (stowed) size otherwise; the sound loops while lit
      mm boostfx off
      mm boostfxfor <creature refId prefix> <speed> <sound id or -> <Node_Prefix> <scale> [...]
                                                            the same on other players' vehicles (their creature refId
                                                            starts with the prefix): lit above that ground speed or in
                                                            the air
      mm boostfxfor off
      mm hitboxfor <creature refId prefix> <hx> <hy> <hz>   other players whose creature refId starts with the prefix can
                                                            be hit by this player's melee and projectiles anywhere in a
                                                            box of these half extents standing on their feet (0 to 2*hz
                                                            up), turned with them. Hits only; nothing collides with it
      mm hitboxfor off
      mm turretfor <Node_Name> <driver name>|<aimer name>   on that driver's vehicle as drawn here, the node turns to where
                                                            the aimer (its gunner; may be this player) is looking
      mm turretfor off [driver name]
      mm drunk <0..1>                                       drunkenness: the view sways and rolls and walking on foot
                                                            weaves, more the higher it is; eased in and out; 0 = sober
      mm shake <degrees> <seconds>                          shake the view, fading out over that time (a big blast)
      mm impact <ammo refId> [...]                          report where this player's own projectiles of these ids land:
                                                            the client sends the chat command "/mmhit <ammo> <x> <y> <z> <what>" to the
                                                            server (what = refId hit, "terrain" or "water")
      mm impact off                                         stop reporting
      mm jump <height> [group or -] [gravity]               gravity = multiplier on gravity for this driver (default 1;
                                                            2.5 makes the same height a quick hop instead of a float)
      mm jump <height> [group]                              the jump key leaps the driven vehicle this high (0 = off),
                                                            playing this animation group on takeoff
      mm reach <units> [height] [arc degrees]               driver's melee reaches this far, swung from this height (0 = off);
                                                            with an arc, every hostile actor in the sweep is struck and none can dodge
      mm wade <depth>                                       driven vehicle walks the bottom in water up to this deep
      mm step <units>                                       how tall an obstacle the driven vehicle steps onto, changed live
      mm rise <units>                                       lift the view along the camera's up axis (after drive/gunner)
      mm shot <scale> [speed] [rate]                        the player's shots in the vehicle: draw scale, speed, and
                                                            weapon animation rate (shots leave sooner)
      mm shotfor <creature refId> <scale>                   draw scale for shots by OTHER players disguised as that creature
      mm hud <text>                                         one-line vehicle HUD at the top centre of the screen
      mm hud off                                            hide it
      mm bar <fraction> [colour] [tooltip text]             a fourth bar above health in the normal HUD, filled to
                                                            <fraction> (0 to 1). colour = amber (default), red, green,
                                                            blue, yellow, purple or white. The enemy health bar and the
                                                            weapon/spell name move up one row while it shows
      mm bar off                                            hide it
      mm journal on|off                                     (feature level 6) the better journal book in place of the stock
                                                            one: quest index, shared quests, who started what. The server
                                                            fills it in with mm journal q / s / drop / clear: JournalPlus.hpp
      mm off                                                leave vehicle mode
      mm cam <seconds> <x y z tx ty tz> [...]               scripted camera through keys (position, look-at),
                                                            eased, holding the last key until "mm cam off"
      mm camrel <seconds> <x y z tx ty tz> [...]            the same, relative to the player (x right, y forward, z up)
      mm letterbox on [fraction] / mm letterbox off         cinematic bars (default 0.12 of the screen each)
      mm say <seconds> <text>                               subtitle line at the bottom
*/

#include <string>
#include <vector>

#include <osg/Quat>
#include <osg/Vec3f>

namespace MWWorld
{
    class Ptr;
}

namespace MWMechanics
{
    struct Movement;
}

namespace mwmp
{
    class CustomClient
    {
    public:
        // The custom client's feature level, answered by "mm hello v<level>" for any level up to this one
        static const int FEATURE_LEVEL = 6;

        // Returns true if the command was one of ours and has been handled
        static bool handleConsoleCommand(const std::string &command);

        static void update(float dt);
        // after physics each frame: riders (the local gunner, and other players' gunners as drawn here) are put in
        // their seats on the vehicle they ride
        static void afterPhysics();

        // Custom screens: a server message box whose label starts with
        //   @mm:image=<texture path>;title=<title text>
        // on its first line gets that picture and title drawn above it. Returns the label to show in the box.
        // The buttons and the reply to the server are the normal message box's, so nothing else changes.
        static std::string prepareScreen(const std::string &label);
        static void closeScreen();

        // Leave every custom mode, e.g. when disconnecting
        static void reset();

        static bool isDriving();
        static bool isRadioPlaying();   // mm radio: a station is audible, so the game's own music stays off
        static bool isInVehicle();
        static bool takeFallProtection(float height, float damage);   // true: this landing does no fall damage
        static bool isVehicleTarget(const MWWorld::Ptr &victim);       // another player's vehicle with a hit volume

        // Multiplier on the player's run speed while driving (boost while the sneak key is held)
        static float getSpeedMultiplier(bool boosting);
        static float getTopSpeed();   // mm topspeed: units/s, 0 = use the multiplier of the driver's run speed

        // While in a vehicle, where the player's projectiles start and which way they fly (toward the crosshair)
        static bool getLaunchOverride(osg::Vec3f &position, osg::Quat &orientation);
        /// Multiplier on the driver's jump while an mm surge lasts (1 otherwise)
        static float getJumpMultiplier();
        // mm hitboxfor: is this point inside another player's enlarged hit volume? (target = that player)
        static bool findHitVolume(const osg::Vec3f &point, MWWorld::Ptr &target);
        // the activate key with nothing in reach: another player's vehicle (mm hitboxfor) under the crosshair, up to
        // 900 units away, is activated instead
        static bool findActivateVolume(MWWorld::Ptr &target);
        // the same along a swing from origin, towards direction, up to reach; point = where it enters
        static bool findHitVolumeAlong(const osg::Vec3f &origin, const osg::Vec3f &direction, float reach,
            MWWorld::Ptr &target, osg::Vec3f &point);
        // the local player's projectile stopped here (mm impact)
        static void onProjectileStop(const std::string &ammoId, const osg::Vec3f &position, const std::string &what);
        // mm jump: how high a driven vehicle leaps on the jump key (0 = the driver's own jump)
        static float getJumpHeight();
        static void onJump();
        // a driver's melee reach and the height it swings from (mm reach); false = stock reach
        static bool getMeleeReach(float &reach, float &height);
        static bool getMeleeSweep(std::vector<MWWorld::Ptr> &out);   // driver with mm reach <r> <h> <arc>: hostile actors in the sweep
        /// Mouse yaw in a key-steered vehicle: true if it was taken as a look around instead of turning the player
        static bool steerLook(float yaw);
        /// Turns the player's movement keys into the driven vehicle's throttle, steering and glide (mm handling)
        static void applyHandling(MWMechanics::Movement &movement, float dt);
        /// The attack key's state as the weapon should see it: with mm auto, holding it becomes repeated presses
        static bool filterAttackHeld(bool held);
        /// A key went down outside menus and text entry. True if it was ours (End in a vehicle sends /eject).
        static bool onKeyPressed(int scancode);
        /// The local player started a melee swing (chop, slash or thrust): the driven vehicle plays its attack group
        static void onMeleeSwing(const std::string &attackType);
        /// While in a vehicle: draw scale and speed for the player's shots (0 = leave as is). False outside a vehicle.
        static bool getShotOverride(float &scale, float &speed);
        /// Multiplier for the player's weapon animation speed (1 outside a vehicle)
        static float getWeaponRate();
        /// Draw scale for a shot fired by another player (0 = leave as is): set per disguise creature with mm shotfor
        static float getRemoteShotScale(const MWWorld::Ptr &shooter);
    };
}

#endif
