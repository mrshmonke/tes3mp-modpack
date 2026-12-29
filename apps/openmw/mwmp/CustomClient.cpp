#include "CustomClient.hpp"
#include "JournalPlus.hpp"

#include <components/misc/resourcehelpers.hpp>
#include <components/resource/resourcesystem.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <vector>

#include <osg/Group>
#include <components/sceneutil/visitor.hpp>
#include <osg/NodeCallback>
#include <osg/MatrixTransform>
#include <osg/PositionAttitudeTransform>
#include <osg/Geometry>
#include <osg/BlendFunc>
#include <osg/Depth>
#include <osg/LineWidth>

#include <MyGUI_Gui.h>
#include <MyGUI_RenderManager.h>
#include <MyGUI_TextBox.h>
#include <MyGUI_ImageBox.h>

#include <components/misc/stringops.hpp>
#include <components/settings/settings.hpp>
#include <components/openmw-mp/TimedLog.hpp>
#include <components/sceneutil/positionattitudetransform.hpp>

#include "../mwbase/environment.hpp"
#include "../mwbase/mechanicsmanager.hpp"
#include "../mwbase/world.hpp"
#include "../mwbase/windowmanager.hpp"
#include "../mwbase/soundmanager.hpp"
#include "../mwsound/sound.hpp"
#include "../mwsound/sound_decoder.hpp"
#include "Radio.hpp"
#include <components/misc/rng.hpp>

#include "../mwmechanics/actorutil.hpp"
#include "../mwmechanics/creaturestats.hpp"
#include "../mwmechanics/movement.hpp"

#include "../mwphysics/constants.hpp"
#include "../mwphysics/raycasting.hpp"

#include "../mwmechanics/drawstate.hpp"

#include "../mwworld/player.hpp"

#include "../mwrender/animation.hpp"
#include "../mwrender/camera.hpp"
#include "../mwrender/renderingmanager.hpp"

#include "../mwworld/class.hpp"
#include "../mwworld/inventorystore.hpp"
#include "../mwworld/worldimp.hpp"

#include "DedicatedPlayer.hpp"
#include "LocalPlayer.hpp"
#include "MechanicsHelper.hpp"
#include "../mwrender/vismask.hpp"
#include <SDL_keyboard.h>

#include "Main.hpp"
#include "Networking.hpp"
#include "ObjectList.hpp"
#include "PlayerList.hpp"

namespace
{
    // The vehicle model, drawn for the local player only. Uses the player's Ptr for bookkeeping, but its
    // nodes live under our own transform, so nothing in the world or on the network knows about it.
    class VehicleAnimation : public MWRender::Animation
    {
    public:
        VehicleAnimation(const MWWorld::Ptr &ptr, osg::ref_ptr<osg::Group> parent, Resource::ResourceSystem *resourceSystem,
            const std::string &model)
            : MWRender::Animation(ptr, parent, resourceSystem)
        {
            setObjectRoot(model, false, false, false);
            addAnimSource(model, model);
        }
    };

    std::map<std::string, float> remoteShotScales;

    enum class Mode { None, Driver, Gunner };
    enum class Handling { Walk, Car, Hover };

    // mm turret: turns one node of the drawn vehicle about its up axis, on top of whatever its animation does
    class TurretCallback : public osg::NodeCallback
    {
    public:
        float mAngle = 0.f;
        void operator()(osg::Node *node, osg::NodeVisitor *nv) override
        {
            traverse(node, nv);   // the animation's own controllers first
            if (osg::MatrixTransform *bone = dynamic_cast<osg::MatrixTransform*>(node))
            {
                // a node nothing animates still holds what was written last frame: start from its rest pose then
                if (mWritten && bone->getMatrix() == mLast)
                    bone->setMatrix(mRest);
                else
                    mRest = bone->getMatrix();
                osg::Matrix turned = osg::Matrix::rotate(mAngle, osg::Vec3f(0, 0, -1)) * mRest;
                bone->setMatrix(turned);
                mLast = turned;
                mWritten = true;
            }
        }
    private:
        osg::Matrix mRest, mLast;
        bool mWritten = false;
    };

    float number(const std::vector<std::string> &tokens, size_t index, float fallback);

    // mm boostfx: a node drawn at a set size (with a flicker) while lit, at its animated size otherwise
    class FlameCallback : public osg::NodeCallback
    {
    public:
        float mFull = 1.f;
        float mBlend = 0.f;
        void operator()(osg::Node *node, osg::NodeVisitor *nv) override
        {
            traverse(node, nv);
            osg::MatrixTransform *bone = dynamic_cast<osg::MatrixTransform*>(node);
            if (!bone)
                return;
            if (mWritten && bone->getMatrix() == mLast)
                bone->setMatrix(mRest);
            else
                mRest = bone->getMatrix();
            mWritten = false;
            if (mBlend <= 0.f)
                return;
            osg::Vec3d stowed = mRest.getScale();
            if (stowed.x() <= 0.0 || stowed.y() <= 0.0 || stowed.z() <= 0.0)
                return;
            float size = mFull * (0.85f + 0.3f * Misc::Rng::rollClosedProbability());
            auto mix = [&](double from) { return (from + (size - from) * mBlend) / from; };
            osg::Matrix lit = osg::Matrix::scale(mix(stowed.x()), mix(stowed.y()), mix(stowed.z())) * mRest;
            bone->setMatrix(lit);
            mLast = lit;
            mWritten = true;
        }
    private:
        osg::Matrix mRest, mLast;
        bool mWritten = false;
    };

    class PrefixVisitor : public osg::NodeVisitor
    {
    public:
        PrefixVisitor(const std::string &prefix) : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN), mPrefix(prefix) {}
        void apply(osg::Group &group) override
        {
            if (group.getName().size() >= mPrefix.size()
                && Misc::StringUtils::ciEqual(group.getName().substr(0, mPrefix.size()), mPrefix))
                mFound.push_back(&group);
            traverse(group);
        }
        std::vector<osg::Group*> mFound;
    private:
        std::string mPrefix;
    };

    struct FlameSpec
    {
        std::string sound;
        std::vector<std::pair<std::string, float> > nodes;   // name prefix, full scale
        float speed = 0.f;                                   // remote vehicles: lit above this ground speed
    };
    struct FlameSet
    {
        osg::Node *base = nullptr;
        std::vector<std::pair<osg::ref_ptr<osg::Node>, osg::ref_ptr<FlameCallback> > > applied;
        float blend = 0.f;
        bool sounding = false;
        bool hasLast = false;
        osg::Vec3f last;
        float speed = 0.f;
    };
    FlameSpec ownFlames;                                  // mm boostfx
    FlameSet ownFlameSet;
    struct RemoteTurret
    {
        std::string node, aimer;
        osg::Node *base = nullptr;
        osg::ref_ptr<osg::Node> bone;
        osg::ref_ptr<TurretCallback> callback;
    };
    std::map<std::string, RemoteTurret> remoteTurrets;    // mm turretfor, by lower-case driver name

    void releaseTurret(RemoteTurret &turret)
    {
        if (turret.bone && turret.callback)
            turret.bone->removeUpdateCallback(turret.callback);
        turret.bone = nullptr;
        turret.callback = nullptr;
        turret.base = nullptr;
    }

    std::map<std::string, osg::Vec3f> hitVolumes;         // mm hitboxfor, half extents by lower-case refId prefix
    std::map<std::string, FlameSpec> remoteFlames;        // mm boostfxfor, by lower-case creature refId prefix
    std::map<std::string, FlameSet> remoteFlameSets;      // by lower-case player name

    void releaseFlames(FlameSet &set)
    {
        for (auto &entry : set.applied)
            entry.first->removeUpdateCallback(entry.second);
        set.applied.clear();
        set.base = nullptr;
    }

    // Keeps one vehicle's flames attached to its current model and eased toward lit or stowed
    void driveFlames(FlameSet &set, const FlameSpec &spec, osg::Node *base, const MWWorld::Ptr &sounder, bool lit, float dt)
    {
        if (base != set.base)
        {
            releaseFlames(set);
            set.base = base;
            if (base)
                for (const auto &wanted : spec.nodes)
                {
                    PrefixVisitor find(wanted.first);
                    base->accept(find);
                    for (osg::Group *node : find.mFound)
                    {
                        osg::ref_ptr<FlameCallback> callback = new FlameCallback;
                        callback->mFull = wanted.second;
                        node->addUpdateCallback(callback);
                        set.applied.emplace_back(node, callback);
                    }
                }
        }
        float step = dt / 0.15f;
        set.blend = lit ? std::min(1.f, set.blend + step) : std::max(0.f, set.blend - step);
        for (auto &entry : set.applied)
            entry.second->mBlend = set.blend;
        bool wantSound = lit && !spec.sound.empty() && spec.sound != "-" && !sounder.isEmpty();
        if (wantSound != set.sounding && !sounder.isEmpty())
        {
            try
            {
                MWBase::SoundManager *sounds = MWBase::Environment::get().getSoundManager();
                if (wantSound)
                    sounds->playSound3D(sounder, spec.sound, 1.f, 1.f, MWSound::Type::Sfx, MWSound::PlayMode::Loop);
                else
                    sounds->stopSound3D(sounder, spec.sound);
            }
            catch (std::exception&) {}
            set.sounding = wantSound;
        }
    }

    void stopFlames(FlameSet &set, const FlameSpec &spec, const MWWorld::Ptr &sounder)
    {
        if (set.sounding && !sounder.isEmpty())
        {
            try { MWBase::Environment::get().getSoundManager()->stopSound3D(sounder, spec.sound); }
            catch (std::exception&) {}
        }
        set.sounding = false;
        releaseFlames(set);
        set.blend = 0.f;
    }

    FlameSpec parseFlames(const std::vector<std::string> &tokens, size_t from)
    {
        FlameSpec spec;
        if (from < tokens.size())
            spec.sound = tokens[from];
        for (size_t i = from + 1; i + 1 < tokens.size(); i += 2)
        {
            std::string prefix = tokens[i];
            std::replace(prefix.begin(), prefix.end(), '_', ' ');
            spec.nodes.emplace_back(prefix, osg::clampBetween(number(tokens, i + 1, 1.f), 0.001f, 100.f));
        }
        return spec;
    }

    // mm pose: an extra turn and shift on one bone, on top of whatever the animation wrote this frame
    class PoseCallback : public osg::NodeCallback
    {
    public:
        osg::Quat mTurn;
        osg::Vec3f mShift;
        float mWeight = 0.f;
        void operator()(osg::Node *node, osg::NodeVisitor *nv) override
        {
            traverse(node, nv);
            if (osg::MatrixTransform *bone = dynamic_cast<osg::MatrixTransform*>(node))
            {
                if (mWritten && bone->getMatrix() == mLast)
                    bone->setMatrix(mRest);
                else
                    mRest = bone->getMatrix();
                osg::Quat turn;
                turn.slerp(mWeight, osg::Quat(), mTurn);
                osg::Matrix posed = osg::Matrix::rotate(turn) * mRest;
                posed.setTrans(posed.getTrans() + mShift * mWeight);
                bone->setMatrix(posed);
                mLast = posed;
                mWritten = true;
            }
        }
    private:
        osg::Matrix mRest, mLast;
        bool mWritten = false;
    };

    struct PoseBone
    {
        std::string name;
        osg::Quat turn;
        osg::Vec3f shift;
    };
    struct Pose
    {
        std::vector<PoseBone> bones;
        std::vector<std::pair<osg::ref_ptr<osg::Node>, osg::ref_ptr<PoseCallback> > > applied;
        osg::Node *base = nullptr;
        float weight = 0.f;
        bool local = false;
        bool hasStart = false;
        osg::Vec3f start;
        float age = 0.f;
    };
    std::map<std::string, Pose> poses;   // by lower-case player name ("" = the local player)

    void releasePose(Pose &pose)
    {
        for (auto &entry : pose.applied)
            entry.first->removeUpdateCallback(entry.second);
        pose.applied.clear();
        pose.base = nullptr;
    }

    struct State
    {
        Mode mode = Mode::None;
        std::string model;
        float scale = 1.f;
        float distance = 900.f;
        float height = 400.f;
        float speed = 2.5f;
        float boost = 1.6f;
        float step = 34.f;
        float shotScale = 0.f;
        float shotSpeed = 0.f;
        float weaponRate = 1.f;
        float stride = 0.f; // ground speed of walkforward at playback 1 (0 = read it from the animation)
        std::string driverName;
        std::vector<osg::Vec3f> launchOffsets;
        size_t nextSwing = 0;
        float visualZ = 0.f;
        float tiltLength = 0.f, tiltWidth = 0.f;   // mm tilt: spans of the four ground samples (0 = level)
        float tiltPitch = 0.f, tiltRoll = 0.f;     // smoothed, radians
        float hover = 0.f, hoverBob = 0.f, bobTime = 0.f;
        float surgeSpeed = 1.f, surgeJump = 1.f, surgeTime = 0.f;   // mm surge: timed speed and jump multipliers
        std::map<int, std::string> keys;           // mm key: scancode -> chat command sent while in the vehicle
        Handling handling = Handling::Walk;        // mm handling
        float handlingAccel = 1.5f;                // how fast throttle builds, 1/s
        float handlingTurn = 1.5f;                 // car: steering rate, rad/s
        float handlingLean = 0.f;                  // hover: lean into moves, rad
        float throttle = 0.f, slide = 0.f;         // eased forward and sideways drive, -1..1
        float steer = 0.f;                         // eased steering input, -1..1
        float lookYaw = 0.f, lookIdle = 0.f;       // car: free look offset and time since the mouse moved
        std::string turretNode, turretGunner;      // mm turret
        osg::ref_ptr<TurretCallback> turret;
        bool hasSeat = false, hasEye = false;      // mm seat, mm eye (gunner)
        float eyeAlign = 0.f;                      // seconds left of holding the view on the vehicle's facing
        bool eyeYawValid = false;                  // the seat view turns with the vehicle
        float eyeDriverYaw = 0.f;
        osg::Vec3f seat, eye;
        float jumpHeight = 0.f;                    // mm jump
        std::string jumpGroup;
        float meleeReach = 0.f;                    // mm reach
        float meleeArc = 0.f;                      // mm reach third token, degrees; 0 = one target under the crosshair
        float meleeHeight = 0.f;
        float boostHeld = 0.f;                     // seconds since the speed code last saw the boost key down
        bool boostLogged = false;
        float boostBlend = 0.f;                    // 0..1 eased: camera drops back and the view widens
        float autoRate = 0.f, autoClock = 0.f;
        float topSpeed = 0.f;                      // mm topspeed: ground speed in units/s whatever the driver's own Speed
        // mm chaingun
        float gunRate = 0.f, gunMin = 0.f, gunMax = 0.f, gunRange = 0.f, gunSpread = 0.f;
        std::string gunSound, gunGroup;
        bool gunReport = false, gunHeld = false, gunFiring = false;
        float gunClock = 0.f, gunSpin = 0.f;
        size_t gunBarrel = 0;
        bool armed = true;                         // mm armed 0: weapons stay put away, clicks do nothing     // mm auto: shots per second while attack is held
        size_t nextLaunch = 0;

        osg::ref_ptr<osg::PositionAttitudeTransform> node;
        std::unique_ptr<VehicleAnimation> animation;
        std::string currentGroup;
        std::string oneShotGroup;
        osg::Vec3f lastPosition;
        bool hasLastPosition = false;
        bool reversing = false;
        float blockedTime = 0.f;
        std::set<std::string> climbNever;          // refIds the vehicle never climbs onto (lower case)
        float climb = 0.f;                         // mm climb: tallest obstacle the vehicle gets onto (0 = off)
        float vaultBlend = 0.f;                    // seconds left of easing the drawn vehicle after a climb
        osg::Vec3f visualXY;
        float smoothedSpeed = 0.f;

        bool bodyHidden = false;
        unsigned int bodyMask = ~0u;

        MyGUI::TextBox *hud = nullptr;
        std::string hudText;
    };

    State state;
    bool extraBarShown = false;   // mm bar: the server's extra HUD bar is up
    std::deque<std::string> echoQueue;
    // Things the client tells the server by itself go out as chat commands ("/mmhit ..."): the server kicks a player
    // for a console line it did not send first, so the echo channel can't carry them
    std::deque<std::string> chatQueue;

    // ---- Cutscenes: scripted camera paths, letterbox bars, subtitles ----
    struct CameraKey { osg::Vec3d position; osg::Vec3d target; };
    struct Cutscene
    {
        std::vector<CameraKey> keys;
        float duration = 0.f;
        float time = 0.f;
        bool active = false;

        float letterbox = 0.f;        // current bar height, fraction of the screen
        float letterboxTarget = 0.f;
        MyGUI::Widget *barTop = nullptr;
        MyGUI::Widget *barBottom = nullptr;

        MyGUI::TextBox *subtitle = nullptr;
        float subtitleTime = 0.f;
    };
    Cutscene cutscene;

    MWWorld::World *getWorldImp()
    {
        return static_cast<MWWorld::World*>(MWBase::Environment::get().getWorld());
    }

    MWRender::Camera *getCamera()
    {
        MWWorld::World *world = getWorldImp();
        return world ? world->getRenderingManager()->getCamera() : nullptr;
    }

    std::vector<std::string> split(const std::string &text)
    {
        std::vector<std::string> tokens;
        std::istringstream stream(text);
        std::string token;
        while (stream >> token)
            tokens.push_back(token);
        return tokens;
    }

    float number(const std::vector<std::string> &tokens, size_t index, float fallback)
    {
        if (index >= tokens.size())
            return fallback;
        try { return std::stof(tokens[index]); }
        catch (...) { return fallback; }
    }

    std::string joinFrom(const std::vector<std::string> &tokens, size_t index)
    {
        std::string out;
        for (size_t i = index; i < tokens.size(); ++i)
        {
            if (!out.empty())
                out += " ";
            out += tokens[i];
        }
        return out;
    }

    std::string meshPath(std::string model)
    {
        std::replace(model.begin(), model.end(), '/', '\\');
        std::string lower = Misc::StringUtils::lowerCase(model);
        if (lower.compare(0, 7, "meshes\\") != 0)
            model = "meshes\\" + model;
        return model;
    }

    void setBodyHidden(bool hidden)
    {
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (player.isEmpty() || !player.getRefData().getBaseNode())
            return;
        osg::Node *body = player.getRefData().getBaseNode();

        if (hidden)
        {
            if (!state.bodyHidden)
            {
                state.bodyMask = body->getNodeMask();
                state.bodyHidden = true;
            }
            body->setNodeMask(0);
        }
        else if (state.bodyHidden)
        {
            body->setNodeMask(state.bodyMask);
            state.bodyHidden = false;
        }
    }

    void destroyVisual()
    {
        state.animation.reset();
        if (state.node)
        {
            while (state.node->getNumParents() > 0)
                state.node->getParent(0)->removeChild(state.node);
            state.node = nullptr;
        }
        state.currentGroup.clear();
        state.oneShotGroup.clear();
        state.hasLastPosition = false;
        state.turret = nullptr;
    }

    void createVisual()
    {
        destroyVisual();
        if (state.model.empty())
            return;

        MWWorld::World *world = getWorldImp();
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (!world || player.isEmpty())
            return;

        state.node = new osg::PositionAttitudeTransform;
        // Always drawn while driving: a swing restarting must never let a stale bound cull the whole vehicle for a frame
        state.node->setCullingActive(false);
        world->getRenderingManager()->getLightRoot()->addChild(state.node);

        try
        {
            // Creature models keep their skeleton and animations in x<name>.nif / x<name>.kf, like the game's own
            Resource::ResourceSystem *resources = world->getRenderingManager()->getResourceSystem();
            std::string model = Misc::ResourceHelpers::correctActorModelPath(meshPath(state.model), resources->getVFS());
            state.animation.reset(new VehicleAnimation(player, state.node, resources, model));
            LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: vehicle model %s (walkforward %s, idle %s, attack1 %s)", model.c_str(),
                state.animation->hasAnimation("walkforward") ? "yes" : "NO", state.animation->hasAnimation("idle") ? "yes" : "NO",
                state.animation->hasAnimation("attack1") ? "yes" : "NO");
        }
        catch (std::exception &e)
        {
            LOG_MESSAGE_SIMPLE(TimedLog::LOG_ERROR, "Custom client: could not load vehicle model %s: %s", state.model.c_str(), e.what());
            destroyVisual();
        }
    }

    void playGroup(const std::string &group, bool loop, float speed)
    {
        if (!state.animation || !state.animation->hasAnimation(group))
            return;
        if (loop && state.currentGroup == group)
        {
            state.animation->adjustSpeedMult(group, speed);
            return;
        }
        if (loop && !state.currentGroup.empty())
            state.animation->disable(state.currentGroup);
        state.animation->play(group, MWRender::Animation::AnimPriority(loop ? 1 : 2), MWRender::Animation::BlendMask_All,
            !loop, speed, "start", "stop", 0.f, loop ? std::numeric_limits<size_t>::max() : 0, true);
        if (loop)
            state.currentGroup = group;
        else
            state.oneShotGroup = group;
    }

    bool findDriver(const std::string &name, osg::Vec3f &position, float &yaw);

    void updateVisual(float dt)
    {
        if (!state.animation || !state.node)
            return;
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (player.isEmpty())
            return;

        const ESM::Position &pos = player.getRefData().getPosition();
        osg::Vec3f position = pos.asVec3();
        // The body rises and sinks smoothly when the driver steps onto or off something tall, instead of popping
        if (!state.hasLastPosition || std::abs(position.z() - state.visualZ) > 3000.f)
            state.visualZ = position.z();
        else
            state.visualZ += (position.z() - state.visualZ) * std::min(1.f, dt * 8.f);
        osg::Quat yawTurn(pos.rot[2], osg::Vec3f(0, 0, -1));

        // mm tilt: pitch and roll to the ground under the vehicle, from four samples
        float pitchTarget = 0.f, rollTarget = 0.f;
        if (state.tiltLength > 0.f && state.tiltWidth > 0.f)
        {
            MWWorld::World *world = getWorldImp();
            auto ground = [&](float right, float forward)
            {
                osg::Vec3f at = position + yawTurn * osg::Vec3f(right, forward, 0.f);
                float reach = std::max(state.tiltLength, state.tiltWidth);
                MWPhysics::RayCastingResult hit = world->getRayCasting()->castRay(
                    at + osg::Vec3f(0, 0, reach), at - osg::Vec3f(0, 0, reach), player);
                // a wall or a drop is not ground to lean on: only heights the vehicle could be resting across count
                if (!hit.mHit || std::abs(hit.mHitPos.z() - position.z()) > reach * 0.35f)
                    return position.z();
                return hit.mHitPos.z();
            };
            if (world)
            {
                float front = ground(0.f, state.tiltLength * 0.5f), back = ground(0.f, -state.tiltLength * 0.5f);
                float right = ground(state.tiltWidth * 0.5f, 0.f), left = ground(-state.tiltWidth * 0.5f, 0.f);
                pitchTarget = osg::clampBetween(std::atan2(front - back, state.tiltLength), -0.5f, 0.5f);
                rollTarget = osg::clampBetween(-std::atan2(right - left, state.tiltWidth), -0.5f, 0.5f);
            }
        }
        // a hover vehicle leans into its moves: nose down going forward, banking into a slide
        if (state.handling == Handling::Hover && state.handlingLean > 0.f)
        {
            pitchTarget -= state.throttle * state.handlingLean * 0.5f;
            rollTarget += state.slide * state.handlingLean;
        }

        // mm turret: the named node follows the gunner's facing (or this player's own view)
        if (!state.turretNode.empty())
        {
            if (!state.turret)
            {
                SceneUtil::FindByNameVisitor find(state.turretNode);
                state.node->accept(find);
                if (find.mFoundNode)
                {
                    state.turret = new TurretCallback;
                    find.mFoundNode->addUpdateCallback(state.turret);
                }
                else
                    state.turretNode.clear();
            }
            if (state.turret)
            {
                float aim = pos.rot[2];
                osg::Vec3f unused;
                if (!state.turretGunner.empty())
                    findDriver(state.turretGunner, unused, aim);
                else if (MWRender::Camera *view = getCamera())
                    aim = -view->getVehicleLookYaw();
                state.turret->mAngle = aim - pos.rot[2];
            }
        }
        float ease = std::min(1.f, dt * 6.f);
        state.tiltPitch += (pitchTarget - state.tiltPitch) * ease;
        state.tiltRoll += (rollTarget - state.tiltRoll) * ease;

        // mm hover: drawn above the ground with a slow bob
        state.bobTime += dt;
        float lift = state.hover > 0.f ? state.hover + std::sin(state.bobTime * 2.2f) * state.hoverBob : 0.f;

        // after a climb the body glides to the driver's new spot instead of jumping there
        if (state.vaultBlend > 0.f && state.hasLastPosition)
        {
            state.vaultBlend -= dt;
            float glide = std::min(1.f, dt * 7.f);
            state.visualXY.x() += (position.x() - state.visualXY.x()) * glide;
            state.visualXY.y() += (position.y() - state.visualXY.y()) * glide;
        }
        else
            state.visualXY = position;

        state.node->setPosition(osg::Vec3f(state.visualXY.x(), state.visualXY.y(), state.visualZ + lift));
        state.node->setAttitude(osg::Quat(state.tiltRoll, osg::Vec3f(0, 1, 0)) * osg::Quat(state.tiltPitch, osg::Vec3f(1, 0, 0)) * yawTurn);
        state.node->setScale(osg::Vec3f(state.scale, state.scale, state.scale));

        float speed = 0.f;
        if (state.hasLastPosition && dt > 0.f)
        {
            osg::Vec3f delta = position - state.lastPosition;
            delta.z() = 0.f;
            speed = delta.length() / dt;
            // Moving against the facing plays walkback, if the model has one
            if (speed > 30.f)
                state.reversing = delta * (yawTurn * osg::Vec3f(0, 1, 0)) < 0.f;
        }
        state.lastPosition = position;
        state.hasLastPosition = true;
        state.smoothedSpeed += (speed - state.smoothedSpeed) * std::min(1.f, dt * 8.f);

        bool oneShotPlaying = !state.oneShotGroup.empty() && state.animation->isPlaying(state.oneShotGroup);
        if (!oneShotPlaying)
        {
            state.oneShotGroup.clear();
            if (state.smoothedSpeed > 30.f)
            {
                // Stride length grows with the model's scale, so the legs keep pace with the ground
                float strideSpeed = state.stride;
                if (strideSpeed <= 0.f)
                    strideSpeed = state.animation->getVelocity(state.animation->hasAnimation("walkforward") ? "walkforward" : "runforward")
                        * std::max(0.1f, state.scale);
                if (strideSpeed <= 1.f)
                    strideSpeed = 150.f * std::max(0.1f, state.scale);
                float mult = std::max(0.3f, std::min(3.f, state.smoothedSpeed / strideSpeed));
                if (state.reversing && state.animation->hasAnimation("walkback"))
                    playGroup("walkback", true, mult);
                else if (state.animation->hasAnimation("walkforward"))
                    playGroup("walkforward", true, mult);
                else
                    playGroup("runforward", true, mult);
            }
            else
                playGroup("idle", true, 1.f);
        }

        state.animation->runAnimation(dt);
    }

    // The driver holds a move key and the vehicle stands still for a second: log what is in the way, once per spot
    void reportBlocked(float dt)
    {
        MWWorld::World *world = getWorldImp();
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (!world || player.isEmpty())
            return;
        const MWMechanics::Movement &move = player.getClass().getMovementSettings(player);
        bool pushing = std::abs(move.mPosition[0]) > 0.1f || std::abs(move.mPosition[1]) > 0.1f;
        if (!pushing || state.smoothedSpeed > 15.f)
        {
            state.blockedTime = 0.f;
            return;
        }
        float before = state.blockedTime;
        state.blockedTime += dt;

        const ESM::Position &pos = player.getRefData().getPosition();
        osg::Vec3f at = pos.asVec3();
        osg::Quat turn(pos.rot[2], osg::Vec3f(0, 0, -1));
        osg::Vec3f heading = turn * osg::Vec3f(move.mPosition[0], move.mPosition[1], 0.f);
        heading.normalize();

        // mm climb: a wall, house or rock face the vehicle is tall enough to step onto. The game's own stair-stepping
        // can't do it (eaves and ledges above the driver stop it), so look for the top of what is ahead and put the
        // driver there; the drawn vehicle eases across.
        if (state.climb > 0.f && before >= 0.f && before < 0.3f && state.blockedTime >= 0.3f)
        {
            const MWPhysics::RayCastingInterface *probe = world->getRayCasting();
            // a small vehicle with a low climb only looks a short way ahead (a kerb, not a temple 1000 units off)
            const float farthest = osg::clampBetween(state.climb * 2.f, 210.f, 1200.f);
            for (float reach = 120.f; reach <= farthest; reach += 90.f)
            {
                osg::Vec3f over = at + heading * reach;
                MWPhysics::RayCastingResult top = probe->castRay(over + osg::Vec3f(0, 0, state.climb), over - osg::Vec3f(0, 0, 60), player);
                if (!top.mHit || top.mHitNormal.z() < 0.64f)
                    continue;
                if (!top.mHitObject.isEmpty() && !state.climbNever.empty()
                    && state.climbNever.count(Misc::StringUtils::lowerCase(top.mHitObject.getCellRef().getRefId())))
                    continue;
                float rise = top.mHitPos.z() - at.z();
                if (rise < 25.f || rise > state.climb - 5.f)
                    continue;
                // room to stand: nothing within a driver's height above the landing
                osg::Vec3f stand = top.mHitPos + osg::Vec3f(0, 0, 4);
                if (probe->castSphere(stand + osg::Vec3f(0, 0, 40), stand + osg::Vec3f(0, 0, 150), 30.f).mHit)
                    continue;
                world->moveObject(player, stand.x(), stand.y(), stand.z());
                state.vaultBlend = 0.6f;
                state.blockedTime = 0.f;
                LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: climbed %.0f up, %.0f ahead onto %s", rise, reach,
                    top.mHitObject.isEmpty() ? "terrain" : top.mHitObject.getCellRef().getRefId().c_str());
                return;
            }
        }

        if (state.blockedTime < 1.f)
            return;
        state.blockedTime = -4.f;   // at most one report every five seconds

        auto describe = [](const MWPhysics::RayCastingResult &hit, const osg::Vec3f &from)
        {
            std::ostringstream out;
            if (!hit.mHit)
                return std::string("nothing");
            out << (hit.mHitObject.isEmpty() ? std::string("terrain") : hit.mHitObject.getCellRef().getRefId())
                << " at " << static_cast<int>((hit.mHitPos - from).length()) << ", normal "
                << hit.mHitNormal.x() << " " << hit.mHitNormal.y() << " " << hit.mHitNormal.z()
                << " (" << static_cast<int>(osg::RadiansToDegrees(std::acos(osg::clampBetween(hit.mHitNormal.z(), -1.f, 1.f)))) << " deg)";
            return out.str();
        };
        const MWPhysics::RayCastingInterface *rays = world->getRayCasting();
        osg::Vec3f feet = at + osg::Vec3f(0, 0, 10), waist = at + osg::Vec3f(0, 0, 70), head = at + osg::Vec3f(0, 0, 125);
        LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO,
            "Custom client: blocked at %.0f %.0f %.0f heading %.2f %.2f, on ground %s | under: %s | ahead feet: %s | waist: %s | head: %s | ground ahead: %s",
            at.x(), at.y(), at.z(), heading.x(), heading.y(), world->isOnGround(player) ? "yes" : "no",
            describe(rays->castRay(waist, at - osg::Vec3f(0, 0, 300), player), waist).c_str(),
            describe(rays->castRay(feet, feet + heading * 300.f, player), feet).c_str(),
            describe(rays->castRay(waist, waist + heading * 300.f, player), waist).c_str(),
            describe(rays->castRay(head, head + heading * 300.f, player), head).c_str(),
            describe(rays->castRay(waist + heading * 150.f, waist + heading * 150.f - osg::Vec3f(0, 0, 1500), player), waist + heading * 150.f).c_str());
    }

    void setHud(const std::string &text)
    {
        state.hudText = text;
        if (text.empty())
        {
            if (state.hud)
            {
                MyGUI::Gui::getInstance().destroyWidget(state.hud);
                state.hud = nullptr;
            }
            return;
        }
        MyGUI::IntSize view = MyGUI::RenderManager::getInstance().getViewSize();
        if (!state.hud)
        {
            state.hud = MyGUI::Gui::getInstance().createWidget<MyGUI::TextBox>("SandText",
                MyGUI::IntCoord(0, 36, view.width, 30), MyGUI::Align::Default, "HUD");
            state.hud->setTextAlign(MyGUI::Align::Center);
            state.hud->setNeedMouseFocus(false);
        }
        state.hud->setCoord(MyGUI::IntCoord(0, 36, view.width, 30));
        state.hud->setCaption(MyGUI::UString(text));
    }

    // ---- mm chaingun: tracer streaks, flashes and sparks ----
    struct Streak
    {
        osg::ref_ptr<osg::Geometry> node;
        float life = 0.f;
    };
    std::deque<Streak> streaks;

    osg::StateSet *streakState(float width)
    {
        static osg::ref_ptr<osg::StateSet> thin, thick;
        osg::ref_ptr<osg::StateSet> &set = width > 2.f ? thick : thin;
        if (!set)
        {
            set = new osg::StateSet;
            set->setMode(GL_LIGHTING, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
            set->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
            set->setMode(GL_BLEND, osg::StateAttribute::ON);
            set->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE), osg::StateAttribute::ON);
            osg::ref_ptr<osg::Depth> depth = new osg::Depth;
            depth->setWriteMask(false);
            set->setAttributeAndModes(depth, osg::StateAttribute::ON);
            set->setAttributeAndModes(new osg::LineWidth(width), osg::StateAttribute::ON);
            set->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);
        }
        return set;
    }

    void addLines(const std::vector<osg::Vec3f> &points, const osg::Vec4f &colour, float width, float life)
    {
        MWWorld::World *world = getWorldImp();
        if (!world || points.size() < 2)
            return;
        osg::Group *root = world->getRenderingManager()->getLightRoot();
        if (!root)
            return;
        osg::ref_ptr<osg::Geometry> lines = new osg::Geometry;
        osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array(points.begin(), points.end());
        osg::ref_ptr<osg::Vec4Array> colours = new osg::Vec4Array;
        colours->push_back(colour);
        lines->setVertexArray(vertices);
        lines->setColorArray(colours, osg::Array::BIND_OVERALL);
        lines->addPrimitiveSet(new osg::DrawArrays(GL_LINES, 0, static_cast<int>(points.size())));
        lines->setStateSet(streakState(width));
        lines->setNodeMask(MWRender::Mask_Effect);
        lines->setUseDisplayList(false);
        root->addChild(lines);
        Streak streak;
        streak.node = lines;
        streak.life = life;
        streaks.push_back(streak);
    }

    osg::Vec3f scatter(float size)
    {
        return osg::Vec3f(Misc::Rng::rollClosedProbability() - 0.5f, Misc::Rng::rollClosedProbability() - 0.5f,
            Misc::Rng::rollClosedProbability() - 0.5f) * (2.f * size);
    }

    // One round drawn: a hot streak along the last part of its path, a flash at the muzzle, sparks where it lands
    void drawRound(const osg::Vec3f &muzzle, const osg::Vec3f &end, bool landed)
    {
        const osg::Vec4f core(1.f, 0.78f, 0.45f, 0.95f), glow(1.f, 0.45f, 0.12f, 0.55f);
        osg::Vec3f path = end - muzzle;
        float length = path.normalize();
        if (length < 1.f)
            return;
        // the streak is a stretch of the path, not the whole of it, at a random distance: rounds read as moving
        float streakLength = std::min(length, 900.f + 500.f * Misc::Rng::rollClosedProbability());
        float start = (length - streakLength) * Misc::Rng::rollClosedProbability();
        std::vector<osg::Vec3f> streak = { muzzle + path * start, muzzle + path * (start + streakLength) };
        addLines(streak, glow, 4.f, 0.07f);
        addLines(streak, core, 1.5f, 0.07f);
        std::vector<osg::Vec3f> flash;
        for (int i = 0; i < 4; i++)
        {
            flash.push_back(muzzle);
            flash.push_back(muzzle + path * (40.f + 50.f * Misc::Rng::rollClosedProbability()) + scatter(22.f));
        }
        addLines(flash, glow, 4.f, 0.05f);
        if (landed)
        {
            std::vector<osg::Vec3f> sparks;
            for (int i = 0; i < 5; i++)
            {
                sparks.push_back(end);
                sparks.push_back(end - path * 12.f + scatter(38.f));
            }
            addLines(sparks, core, 1.5f, 0.11f);
        }
    }

    void updateStreaks(float dt)
    {
        for (auto streak = streaks.begin(); streak != streaks.end();)
        {
            streak->life -= dt;
            if (streak->life <= 0.f)
            {
                if (streak->node->getNumParents() > 0)
                    streak->node->getParent(0)->removeChild(streak->node);
                streak = streaks.erase(streak);
            }
            else
                ++streak;
        }
    }

    // mm chaingunfor / chaingunfire: other players' chainguns
    struct RemoteGunSpec
    {
        float rate = 10.f, range = 6000.f;
        std::string sound;
        osg::Vec3f muzzle;
    };
    std::map<std::string, RemoteGunSpec> remoteGunSpecs;   // by lower-case vehicle refId prefix
    struct RemoteGun
    {
        std::string aimer, sound;
        float clock = 0.f;
        bool sounding = false;
    };
    std::map<std::string, RemoteGun> remoteGuns;            // firing now, by lower-case driver name

    void stopGunSound(const MWWorld::Ptr &from, const std::string &sound)
    {
        if (!sound.empty() && !from.isEmpty())
            MWBase::Environment::get().getSoundManager()->stopSound3D(from, sound);
    }

    void stopChaingun()
    {
        if (state.gunFiring)
        {
            stopGunSound(MWMechanics::getPlayer(), state.gunSound);
            if (state.gunReport)
                chatQueue.push_back("/mmgun 0");
        }
        state.gunFiring = false;
        state.gunHeld = false;
        state.gunSpin = 0.f;
    }

    float fallFreeTime = 0.f;   // seconds after leaving a vehicle in which any landing does no fall damage
    bool fallFree = false;   // the next landing does no fall damage (left a vehicle in mid-air)

    void leaveVehicle()
    {
        if (state.mode == Mode::None)
            return;
        // Leaving a vehicle in mid-air (eject at the top of a jump): the fall that follows is the vehicle's, not the pilot's
        if (state.mode == Mode::Driver)
        {
            MWWorld::World *leaveWorld = getWorldImp();
            MWWorld::Ptr pilot = MWMechanics::getPlayer();
            if (leaveWorld && !pilot.isEmpty() && !leaveWorld->isOnGround(pilot))
                fallFree = true;
            fallFreeTime = 8.f;
        }
        state.mode = Mode::None;
        destroyVisual();
        setBodyHidden(false);
        MWPhysics::setPlayerStepSizeUp(MWPhysics::sStepSizeUp);
        MWPhysics::setPlayerMaxSlope(MWPhysics::sMaxSlope);
        MWPhysics::setPlayerWade(0.f);
        if (MWRender::Camera *camera = getCamera())
            camera->setVehicleMode(false, 0.f, 0.f);
        state.launchOffsets.clear();
        state.shotScale = 0.f;
        state.shotSpeed = 0.f;
        state.weaponRate = 1.f;
        state.tiltLength = state.tiltWidth = state.tiltPitch = state.tiltRoll = 0.f;
        state.hover = state.hoverBob = 0.f;
        state.autoRate = 0.f;
        state.topSpeed = 0.f;
        stopChaingun();
        state.gunRate = 0.f;
        state.armed = true;
        if (state.boostBlend > 0.f)
            if (MWWorld::World *w = getWorldImp())
                w->getRenderingManager()->resetFieldOfView();
        state.boostBlend = 0.f;
        state.handling = Handling::Walk;
        state.throttle = state.slide = state.steer = state.lookYaw = 0.f;
        state.turretNode.clear();
        state.turretGunner.clear();
        state.turret = nullptr;
        state.climb = 0.f;
        state.climbNever.clear();
        stopFlames(ownFlameSet, ownFlames, MWMechanics::getPlayer());
        ownFlames = FlameSpec();
        state.hasSeat = state.hasEye = false;
        state.jumpHeight = 0.f;
        state.jumpGroup.clear();
        MWPhysics::setPlayerGravity(1.f);
        MWPhysics::setPlayerPinned(false);
        if (MWRender::Camera *seatCamera = getCamera())
            seatCamera->setVehicleRigid(false);
        state.meleeReach = 0.f;
        state.meleeHeight = 0.f;
        state.meleeArc = 0.f;
        state.vaultBlend = 0.f;
        state.surgeTime = 0.f;
        state.keys.clear();
        setHud("");
    }

    void updateCutscene(float dt)
    {
        MWRender::Camera *camera = getCamera();

        if (cutscene.active && camera && !cutscene.keys.empty())
        {
            cutscene.time += dt;
            CameraKey key = cutscene.keys.back();
            if (cutscene.keys.size() > 1 && cutscene.duration > 0.f && cutscene.time < cutscene.duration)
            {
                float t = cutscene.time / cutscene.duration * (cutscene.keys.size() - 1);
                size_t i = std::min(static_cast<size_t>(t), cutscene.keys.size() - 2);
                float f = t - i;
                f = f * f * (3.f - 2.f * f);   // ease in and out of each key
                const CameraKey &a = cutscene.keys[i];
                const CameraKey &b = cutscene.keys[i + 1];
                key.position = a.position + (b.position - a.position) * f;
                key.target = a.target + (b.target - a.target) * f;
            }
            // A wall or hill between the shot's subject and the camera: bring the camera to the near side of it
            if (MWWorld::World *world = getWorldImp())
            {
                MWPhysics::RayCastingResult hit = world->getRayCasting()->castSphere(key.target, key.position, 20.f);
                if (hit.mHit)
                {
                    osg::Vec3d toCamera = key.position - key.target;
                    double full = toCamera.normalize();
                    double clear = (osg::Vec3d(hit.mHitPos) - key.target) * toCamera - 30.0;
                    if (clear > 100.0 && clear < full)
                        key.position = key.target + toCamera * clear;
                }
            }
            camera->setScriptedView(true, key.position, key.target);
        }

        // letterbox bars slide in and out
        float step = dt * 0.5f;
        if (cutscene.letterbox < cutscene.letterboxTarget)
            cutscene.letterbox = std::min(cutscene.letterboxTarget, cutscene.letterbox + step);
        else if (cutscene.letterbox > cutscene.letterboxTarget)
            cutscene.letterbox = std::max(cutscene.letterboxTarget, cutscene.letterbox - step);

        MyGUI::IntSize view = MyGUI::RenderManager::getInstance().getViewSize();
        int bar = static_cast<int>(view.height * cutscene.letterbox);
        if (bar > 0)
        {
            if (!cutscene.barTop)
            {
                cutscene.barTop = MyGUI::Gui::getInstance().createWidget<MyGUI::Widget>("FullBlackBG", MyGUI::IntCoord(), MyGUI::Align::Default, "HUD");
                cutscene.barBottom = MyGUI::Gui::getInstance().createWidget<MyGUI::Widget>("FullBlackBG", MyGUI::IntCoord(), MyGUI::Align::Default, "HUD");
                cutscene.barTop->setNeedMouseFocus(false);
                cutscene.barBottom->setNeedMouseFocus(false);
            }
            cutscene.barTop->setCoord(0, 0, view.width, bar);
            cutscene.barBottom->setCoord(0, view.height - bar, view.width, bar);
        }
        else if (cutscene.barTop)
        {
            MyGUI::Gui::getInstance().destroyWidget(cutscene.barTop);
            MyGUI::Gui::getInstance().destroyWidget(cutscene.barBottom);
            cutscene.barTop = cutscene.barBottom = nullptr;
        }

        if (cutscene.subtitle)
        {
            cutscene.subtitleTime -= dt;
            if (cutscene.subtitleTime <= 0.f)
            {
                MyGUI::Gui::getInstance().destroyWidget(cutscene.subtitle);
                cutscene.subtitle = nullptr;
            }
            else
            {
                int y = view.height - std::max(bar, 40) - 50;
                cutscene.subtitle->setCoord(view.width / 8, y, view.width * 3 / 4, 48);
            }
        }
    }

    void showSubtitle(const std::string &text, float seconds)
    {
        if (!cutscene.subtitle)
        {
            cutscene.subtitle = MyGUI::Gui::getInstance().createWidget<MyGUI::TextBox>("SandText", MyGUI::IntCoord(), MyGUI::Align::Default, "HUD");
            cutscene.subtitle->setTextAlign(MyGUI::Align::Center);
            cutscene.subtitle->setNeedMouseFocus(false);
            cutscene.subtitle->setTextShadow(true);
        }
        cutscene.subtitle->setCaption(MyGUI::UString(text));
        cutscene.subtitleTime = seconds;
    }

    void stopCamera()
    {
        cutscene.active = false;
        cutscene.keys.clear();
        if (MWRender::Camera *camera = getCamera())
            camera->setScriptedView(false);
    }

    // Where a named player is drawn right now (the local player included)
    bool findDrawn(const std::string &name, osg::Vec3f &position, float &yaw, MWWorld::Ptr *out = nullptr)
    {
        mwmp::LocalPlayer *local = mwmp::Main::get().getLocalPlayer();
        MWWorld::Ptr ptr;
        if (local && Misc::StringUtils::ciEqual(local->npc.mName, name))
            ptr = MWMechanics::getPlayer();
        else
            for (const auto &guid : mwmp::PlayerList::getPlayerGuids())
            {
                mwmp::DedicatedPlayer *other = mwmp::PlayerList::getPlayer(guid);
                if (other && Misc::StringUtils::ciEqual(other->npc.mName, name))
                {
                    ptr = other->getPtr();
                    break;
                }
            }
        if (ptr.isEmpty() || !ptr.isInCell())
            return false;
        const ESM::Position &at = ptr.getRefData().getPosition();
        position = at.asVec3();
        yaw = at.rot[2];
        if (out)
            *out = ptr;
        return true;
    }

    // mm gun: weapons that fire on every click when carried on foot
    struct Gun
    {
        float rate = 1.f, recoil = 0.f, speed = 0.f, scale = 0.f;
    };
    std::map<std::string, Gun> guns;   // by lower-case weapon refId
    std::set<std::string> impactAmmo;  // mm impact: lower-case ammo ids whose landing spot is reported
    float shakeStrength = 0.f, shakeTime = 0.f, shakeLeft = 0.f, shakeClock = 0.f;   // mm shake
    // mm radio: an internet radio station as a quiet music track. The station is one RadioStream (its own thread);
    // the game's sound output pulls from it through this decoder, which never waits and never ends.
    struct RadioDecoder final : public MWSound::Sound_Decoder
    {
        std::shared_ptr<mwmp::RadioStream> mRadio;

        explicit RadioDecoder(std::shared_ptr<mwmp::RadioStream> radio) : MWSound::Sound_Decoder(nullptr), mRadio(radio) {}

        void open(const std::string &) override {}
        void close() override {}
        std::string getName() override { return "radio " + mRadio->getUrl(); }
        void getInfo(int *samplerate, MWSound::ChannelConfig *chans, MWSound::SampleType *type) override
        {
            *samplerate = mwmp::RadioStream::SAMPLE_RATE;
            *chans = MWSound::ChannelConfig_Stereo;
            *type = MWSound::SampleType_Int16;
        }
        size_t read(char *buffer, size_t bytes) override { return mRadio->read(buffer, bytes); }
        size_t getSampleOffset() override { return 0; }
    };

    const float RADIO_FADE = 2.f;                  // seconds from silent to the asked volume and back
    std::shared_ptr<mwmp::RadioStream> radio;      // the station, while one is wanted or still fading out
    MWBase::SoundStream *radioTrack = nullptr;     // its track in the sound manager (checked with isTrackActive before use)
    bool radioWanted = false;
    float radioVolume = 0.f;                       // asked volume, a share of the player's own Music volume
    float radioLevel = 0.f;                        // 0..1 fade
    bool radioHeard = false;

    void dropRadio()
    {
        MWBase::SoundManager *sound = MWBase::Environment::get().getSoundManager();
        if (radioTrack && sound && sound->isTrackActive(radioTrack))
            sound->stopTrack(radioTrack);
        radioTrack = nullptr;
        radio.reset();
        radioWanted = false;
        radioLevel = 0.f;
        radioHeard = false;
    }

    void updateRadio(float dt)
    {
        if (!radio)
            return;
        MWBase::SoundManager *sound = MWBase::Environment::get().getSoundManager();

        std::string status = radio->takeStatus();
        if (!status.empty())
            LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: radio %s", status.c_str());

        if (radioTrack && !sound->isTrackActive(radioTrack))
            radioTrack = nullptr;   // the sound manager let it go (a cleared scene)
        if (!radioTrack && radioWanted)
        {
            radioTrack = sound->playTrack(MWSound::DecoderPtr(new RadioDecoder(radio)), MWSound::Type::Music);
            if (radioTrack)
                radioTrack->setVolume(0.f);
        }

        const bool playing = radio->isPlaying();
        if (playing != radioHeard)
        {
            radioHeard = playing;
            LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: radio %s", playing ? "is audible" : "went quiet");
        }

        // fade in once there is sound, out when switched off; the game's music gives way while the radio is heard
        const float goal = radioWanted && playing ? 1.f : 0.f;
        const float step = dt / RADIO_FADE;
        radioLevel = goal > radioLevel ? std::min(goal, radioLevel + step) : std::max(goal, radioLevel - step);
        if (radioTrack)
            radioTrack->setVolume(radioVolume * radioLevel);
        if (radioWanted && playing && sound->isMusicPlaying())
            sound->stopMusic();

        if (!radioWanted && radioLevel <= 0.f)
            dropRadio();
    }

    float drunkTarget = 0.f, drunkNow = 0.f, drunkClock = 0.f;   // mm drunk: 0 sober .. 1 blackout; eased, never a jump
    bool drunkApplied = false;
    float gunRecover = 0.f;            // view kick still to settle back, radians

    const Gun *readiedGun()
    {
        if (guns.empty() || state.mode != Mode::None)
            return nullptr;
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (player.isEmpty())
            return nullptr;
        MWWorld::InventoryStore &store = player.getClass().getInventoryStore(player);
        MWWorld::ContainerStoreIterator weapon = store.getSlot(MWWorld::InventoryStore::Slot_CarriedRight);
        if (weapon == store.end())
            return nullptr;
        auto found = guns.find(Misc::StringUtils::lowerCase(weapon->getCellRef().getRefId()));
        return found == guns.end() ? nullptr : &found->second;
    }

    struct Rider
    {
        std::string driver;
        osg::Vec3f seat;
    };
    std::map<std::string, Rider> riders;   // other players' seats, by lower-case rider name

    bool findDriver(const std::string &name, osg::Vec3f &position, float &yaw)
    {
        for (const auto &guid : mwmp::PlayerList::getPlayerGuids())
        {
            mwmp::DedicatedPlayer *player = mwmp::PlayerList::getPlayer(guid);
            if (player && Misc::StringUtils::ciEqual(player->npc.mName, name))
            {
                position = osg::Vec3f(player->position.pos[0], player->position.pos[1], player->position.pos[2]);
                yaw = player->position.rot[2];
                return true;
            }
        }
        return false;
    }
}

namespace mwmp
{
    bool CustomClient::handleConsoleCommand(const std::string &command)
    {
        std::vector<std::string> tokens = split(command);
        if (tokens.size() < 2 || !Misc::StringUtils::ciEqual(tokens[0], "mm"))
            return false;

        LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client command: %s", command.c_str());

        // Echo it back (after this packet is processed), so the server knows we ran it
        echoQueue.push_back(command);

        const std::string verb = Misc::StringUtils::lowerCase(tokens[1]);

        if (verb == "hello")
            return true;

        if (verb == "caps")
        {
            // which verbs this build knows: answered with the chat command /mmcaps <feature level>
            chatQueue.push_back("/mmcaps " + std::to_string(FEATURE_LEVEL));
            return true;
        }

        if (verb == "drive")
        {
            leaveVehicle();
            state.mode = Mode::Driver;
            state.model = tokens.size() > 2 ? tokens[2] : "";
            state.scale = number(tokens, 3, 1.f);
            state.distance = number(tokens, 4, 900.f);
            state.height = number(tokens, 5, 400.f);
            state.speed = number(tokens, 6, 2.5f);
            state.boost = number(tokens, 7, 1.6f);
            state.step = number(tokens, 8, 120.f);
            state.stride = number(tokens, 9, 0.f);
            MWPhysics::setPlayerStepSizeUp(state.step);
            // Start looking slightly down (10th token, degrees, default 12) so the whole vehicle is in frame below
            // the crosshair instead of the camera staring level over its head; the mouse moves it freely afterwards
            {
                float lookDown = osg::DegreesToRadians(osg::clampBetween(number(tokens, 10, 12.f), -60.f, 60.f));
                MWWorld::Ptr driver = MWMechanics::getPlayer();
                if (MWWorld::World *w = getWorldImp())
                    if (!driver.isEmpty())
                    {
                        const ESM::Position &at = driver.getRefData().getPosition();
                        w->rotateObject(driver, lookDown, at.rot[1], at.rot[2]);
                    }
            }
            if (MWRender::Camera *camera = getCamera())
            {
                camera->setVehicleFocus(false);
                camera->setVehicleMode(true, state.distance, state.height);
            }
            createVisual();
            setBodyHidden(true);
            return true;
        }

        if (verb == "gunner")
        {
            leaveVehicle();
            state.mode = Mode::Gunner;
            state.distance = number(tokens, 2, 0.f);
            state.height = number(tokens, 3, 400.f);
            state.driverName = joinFrom(tokens, 4);
            // Same starting look-down as the driver's default (the name is last, so there is no token for it)
            {
                MWWorld::Ptr gunner = MWMechanics::getPlayer();
                if (MWWorld::World *w = getWorldImp())
                    if (!gunner.isEmpty())
                    {
                        const ESM::Position &at = gunner.getRefData().getPosition();
                        w->rotateObject(gunner, osg::DegreesToRadians(10.f), at.rot[1], at.rot[2]);
                    }
            }
            if (MWRender::Camera *camera = getCamera())
                camera->setVehicleMode(true, state.distance, state.height);
            setBodyHidden(true);
            return true;
        }

        if (verb == "shotfor")
        {
            // mm shotfor <creature refId> <scale>: shots fired by OTHER players disguised as that creature are drawn at
            // this scale (scale 0 removes the rule). Kept until disconnect.
            if (tokens.size() > 3)
            {
                std::string refId = Misc::StringUtils::lowerCase(tokens[2]);
                float scale = osg::clampBetween(number(tokens, 3, 0.f), 0.f, 50.f);
                if (scale > 0.f)
                    remoteShotScales[refId] = scale;
                else
                    remoteShotScales.erase(refId);
            }
            return true;
        }

        if (verb == "shot")
        {
            // mm shot <scale> [speed] [rate]: rate multiplies the weapon animation speed, so shots leave sooner; how the player's shots are drawn and how fast they fly while in the vehicle
            state.shotScale = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 50.f);
            state.shotSpeed = osg::clampBetween(number(tokens, 3, 0.f), 0.f, 20000.f);
            state.weaponRate = osg::clampBetween(number(tokens, 4, 1.f), 0.25f, 10.f);
            return true;
        }

        if (verb == "model")
        {
            // mm model <path>: swap the drawn vehicle only; camera, rise, fire points and shot settings stay
            // mm model <path> <group>: also play that group once from its first frame, with no frame of idle before it
            if (state.mode == Mode::Driver && tokens.size() > 2)
            {
                if (tokens[2] != state.model)
                {
                    state.model = tokens[2];
                    releaseFlames(ownFlameSet);   // the new model has its own flame nodes
                    createVisual();
                }
                if (tokens.size() > 3)
                    playGroup(Misc::StringUtils::lowerCase(tokens[3]), false, 1.f);
                // Pose and place it now, so the new model never shows a frame at the origin or in its bind pose
                updateVisual(0.f);
            }
            return true;
        }

        if (verb == "tilt")
        {
            // mm tilt <length> <width>: the drawn vehicle pitches and rolls to the ground under it; mm tilt 0 = level
            state.tiltLength = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 8000.f);
            state.tiltWidth = osg::clampBetween(number(tokens, 3, state.tiltLength), 0.f, 8000.f);
            return true;
        }

        if (verb == "hover")
        {
            // mm hover <height> [bob]: the drawn vehicle floats that far above the driver's feet, bobbing gently
            state.hover = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 4000.f);
            state.hoverBob = osg::clampBetween(number(tokens, 3, state.hover * 0.08f), 0.f, 1000.f);
            return true;
        }

        if (verb == "key")
        {
            // mm key <key name> <chat command>: in the vehicle, that key sends the command (mm key <name> alone unbinds).
            // Key names are SDL's: V, F, Home, Space... End sends /eject unless bound to something else.
            if (state.mode != Mode::None && tokens.size() > 2)
            {
                SDL_Scancode code = SDL_GetScancodeFromName(tokens[2].c_str());
                std::string command = joinFrom(tokens, 3);
                if (code != SDL_SCANCODE_UNKNOWN)
                {
                    if (command.empty())
                        state.keys.erase(code);
                    else
                        state.keys[code] = command;
                }
            }
            return true;
        }

        if (verb == "surge")
        {
            // mm surge <speed mult> <jump mult> <seconds>: a timed burst on top of the vehicle's speed and jump
            state.surgeSpeed = osg::clampBetween(number(tokens, 2, 1.f), 0.1f, 10.f);
            state.surgeJump = osg::clampBetween(number(tokens, 3, 1.f), 0.1f, 10.f);
            state.surgeTime = osg::clampBetween(number(tokens, 4, 0.f), 0.f, 600.f);
            return true;
        }

        if (verb == "handling")
        {
            // mm handling car <accel> <turn deg/s>: forward/back are throttle with momentum, left/right steer the
            //   heading, no strafing, and the mouse looks around the vehicle without turning it
            // mm handling hover <accel> <lean deg>: strafing with glide, leaning into moves
            // mm handling walk: back to the default (direct, like a person)
            // accel = how fast it reaches full speed, in 1/seconds (1.5 = two thirds of a second)
            std::string kind = tokens.size() > 2 ? Misc::StringUtils::lowerCase(tokens[2]) : "walk";
            state.handling = kind == "car" ? Handling::Car : kind == "hover" ? Handling::Hover : Handling::Walk;
            state.handlingAccel = osg::clampBetween(number(tokens, 3, 1.5f), 0.1f, 20.f);
            if (state.handling == Handling::Car)
                state.handlingTurn = osg::DegreesToRadians(osg::clampBetween(number(tokens, 4, 90.f), 5.f, 360.f));
            else
                state.handlingLean = osg::DegreesToRadians(osg::clampBetween(number(tokens, 4, 0.f), 0.f, 45.f));
            state.throttle = state.slide = state.steer = state.lookYaw = 0.f;
            if (MWRender::Camera *camera = getCamera())
                camera->setVehicleYawOffset(0.f);
            return true;
        }

        if (verb == "turret")
        {
            // mm turret <node name> [gunner name]: that node of the drawn vehicle turns to the named gunner's facing,
            // or to this player's own view when no name is given; mm turret alone stops it
            if (state.turret && state.node)
            {
                SceneUtil::FindByNameVisitor find(state.turretNode);
                state.node->accept(find);
                if (find.mFoundNode)
                    find.mFoundNode->removeUpdateCallback(state.turret);
            }
            state.turret = nullptr;
            state.turretNode = tokens.size() > 2 ? tokens[2] : "";
            state.turretGunner = joinFrom(tokens, 3);
            return true;
        }

        if (verb == "armed")
        {
            // mm armed 0|1: 0 keeps this seat's weapons put away so a click does nothing; 1 (default) keeps them readied
            state.armed = number(tokens, 2, 1.f) != 0.f;
            return true;
        }

        if (verb == "topspeed")
        {
            // mm topspeed <units/s>: the vehicle's ground speed, whatever the driver's own Speed and Athletics
            // (boost and surge still multiply it). 0 = back to the mm drive multiplier of the driver's run speed
            state.topSpeed = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 20000.f);
            return true;
        }

        if (verb == "chaingun")
        {
            // mm chaingun <rounds/s> <dmg min> <dmg max> <range> <spread deg> <loop sound|-> <anim group|-> [report 0|1]
            // mm chaingun off
            stopChaingun();
            state.gunRate = 0.f;
            if (tokens.size() > 2 && !Misc::StringUtils::ciEqual(tokens[2], "off"))
            {
                state.gunRate = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 40.f);
                state.gunMin = std::max(0.f, number(tokens, 3, 1.f));
                state.gunMax = std::max(state.gunMin, number(tokens, 4, state.gunMin));
                state.gunRange = osg::clampBetween(number(tokens, 5, 6000.f), 100.f, 30000.f);
                state.gunSpread = osg::clampBetween(number(tokens, 6, 1.f), 0.f, 20.f);
                state.gunSound = tokens.size() > 7 && tokens[7] != "-" ? tokens[7] : std::string();
                state.gunGroup = tokens.size() > 8 && tokens[8] != "-" ? tokens[8] : std::string();
                state.gunReport = number(tokens, 9, 0.f) != 0.f;
            }
            return true;
        }

        if (verb == "chaingunfor")
        {
            // mm chaingunfor <refId prefix> <rounds/s> <range> <loop sound|-> <x y z muzzle>   |   mm chaingunfor off
            if (tokens.size() < 4)
            {
                remoteGunSpecs.clear();
                return true;
            }
            RemoteGunSpec spec;
            spec.rate = osg::clampBetween(number(tokens, 3, 10.f), 1.f, 40.f);
            spec.range = osg::clampBetween(number(tokens, 4, 6000.f), 100.f, 30000.f);
            spec.sound = tokens.size() > 5 && tokens[5] != "-" ? tokens[5] : std::string();
            spec.muzzle = osg::Vec3f(number(tokens, 6, 0.f), number(tokens, 7, 0.f), number(tokens, 8, 0.f));
            remoteGunSpecs[Misc::StringUtils::lowerCase(tokens[2])] = spec;
            return true;
        }

        if (verb == "chaingunfire")
        {
            // mm chaingunfire 1|0 <driver name>|<aimer name>: that vehicle's chaingun starts or stops firing
            bool on = number(tokens, 2, 0.f) != 0.f;
            std::string names = joinFrom(tokens, 3);
            size_t bar = names.find('|');
            std::string driver = Misc::StringUtils::lowerCase(bar == std::string::npos ? names : names.substr(0, bar));
            auto old = remoteGuns.find(driver);
            if (old != remoteGuns.end())
            {
                osg::Vec3f at;
                float yaw = 0.f;
                MWWorld::Ptr ptr;
                if (old->second.sounding && findDrawn(driver, at, yaw, &ptr))
                    stopGunSound(ptr, old->second.sound);
                remoteGuns.erase(old);
            }
            if (on && !driver.empty())
            {
                RemoteGun gun;
                gun.aimer = bar == std::string::npos ? driver : names.substr(bar + 1);
                remoteGuns[driver] = gun;
            }
            return true;
        }

        if (verb == "auto")
        {
            // mm auto <shots per second>: holding attack keeps firing; mm auto 0 = one shot per click
            state.autoRate = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 30.f);
            return true;
        }

        if (verb == "mend")
        {
            // mm mend: fill the player's health to its fortified maximum. A console ModCurrentHealth or a server stats
            // packet can't raise health that is already above the unfortified maximum, so a hurt driver whose vehicle
            // armour (Fortify Health) is about to be removed would drop below zero and die. Send this just before.
            MWWorld::Ptr player = MWMechanics::getPlayer();
            if (!player.isEmpty())
            {
                MWMechanics::CreatureStats &stats = player.getClass().getCreatureStats(player);
                MWMechanics::DynamicStat<float> health = stats.getHealth();
                float before = health.getCurrent();
                health.setCurrent(std::max(health.getCurrentModified(), health.getModified()), false, true);
                stats.setHealth(health);
                LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: mend health %.0f -> %.0f (own maximum %.0f)",
                    before, health.getCurrent(), health.getModified());
            }
            return true;
        }

        if (verb == "wade")
        {
            // mm wade <depth>: the driven vehicle walks on the bottom in water up to this deep (no swimming, no
            // drowning, full speed); deeper than that it floats with that much of it under water. 0 = off
            if (state.mode == Mode::Driver)
                MWPhysics::setPlayerWade(osg::clampBetween(number(tokens, 2, 0.f), 0.f, 6000.f));
            return true;
        }

        if (verb == "seat" || verb == "eye")
        {
            // Only a gunner has a seat: mm gunner <distance> <height> <driver> comes first
            if (state.mode != Mode::Gunner)
                return true;
            osg::Vec3f spot(number(tokens, 2, 0.f), number(tokens, 3, 0.f), number(tokens, 4, 0.f));
            if (verb == "seat")
            {
                state.seat = spot;
                state.hasSeat = true;
                MWPhysics::setPlayerPinned(true);
            }
            else
            {
                state.eye = spot;
                state.hasEye = true;
                state.eyeYawValid = false;   // start looking the way the vehicle faces, then turn with it
                state.eyeAlign = 1.2f;       // held for a moment: the server's own teleport to the seat resets facing
                if (MWRender::Camera *camera = getCamera())
                    camera->setVehicleRigid(true);
            }
            return true;
        }

        if (verb == "rider")
        {
            if (tokens.size() > 2 && Misc::StringUtils::ciEqual(tokens[2], "off"))
            {
                std::string who = Misc::StringUtils::lowerCase(joinFrom(tokens, 3));
                // Riders pass through things while seated (see afterPhysics): solid again once they step off
                for (const auto &entry : riders)
                    if (who.empty() || entry.first == who)
                    {
                        osg::Vec3f at;
                        float yaw = 0.f;
                        MWWorld::Ptr ptr;
                        MWWorld::World *riderWorld = getWorldImp();
                        if (riderWorld && findDrawn(entry.first, at, yaw, &ptr))
                            riderWorld->setActorCollisionMode(ptr, true, true);
                    }
                if (who.empty())
                    riders.clear();
                else
                    riders.erase(who);
                return true;
            }
            std::string names = joinFrom(tokens, 5);
            size_t bar = names.find('|');
            if (bar == std::string::npos || bar == 0 || bar + 1 >= names.size())
                return true;
            Rider rider;
            rider.driver = names.substr(bar + 1);
            rider.seat = osg::Vec3f(number(tokens, 2, 0.f), number(tokens, 3, 0.f), number(tokens, 4, 0.f));
            riders[Misc::StringUtils::lowerCase(names.substr(0, bar))] = rider;
            return true;
        }

        if (verb == "gun")
        {
            if (tokens.size() < 3)
                return true;
            std::string id = Misc::StringUtils::lowerCase(tokens[2]);
            if (id == "off")
            {
                if (tokens.size() > 3)
                    guns.erase(Misc::StringUtils::lowerCase(tokens[3]));
                else
                    guns.clear();
                return true;
            }
            Gun gun;
            gun.rate = osg::clampBetween(number(tokens, 3, 6.f), 0.2f, 40.f);
            gun.recoil = osg::DegreesToRadians(osg::clampBetween(number(tokens, 4, 0.f), 0.f, 20.f));
            gun.speed = osg::clampBetween(number(tokens, 5, 0.f), 0.f, 30000.f);
            gun.scale = osg::clampBetween(number(tokens, 6, 0.f), 0.f, 50.f);
            guns[id] = gun;
            return true;
        }

        if (verb == "pose")
        {
            if (tokens.size() < 3)
                return true;
            if (Misc::StringUtils::ciEqual(tokens[2], "off"))
            {
                std::string who = Misc::StringUtils::lowerCase(joinFrom(tokens, 3));
                if (tokens.size() == 3)
                {
                    for (auto &entry : poses)
                        releasePose(entry.second);
                    poses.clear();
                }
                else
                {
                    LocalPlayer *self = Main::get().getLocalPlayer();
                    if (self && Misc::StringUtils::ciEqual(self->npc.mName, who))
                        who.clear();
                    auto found = poses.find(who);
                    if (found != poses.end())
                    {
                        releasePose(found->second);
                        poses.erase(found);
                    }
                }
                return true;
            }
            Pose pose;
            std::istringstream spec(tokens[2]);
            std::string part;
            while (std::getline(spec, part, ';'))
            {
                std::vector<std::string> fields;
                std::istringstream fieldStream(part);
                std::string field;
                while (std::getline(fieldStream, field, ':'))
                    fields.push_back(field);
                if (fields.size() < 4)
                    continue;
                PoseBone bone;
                bone.name = fields[0];
                std::replace(bone.name.begin(), bone.name.end(), '_', ' ');
                bone.turn = osg::Quat(osg::DegreesToRadians(number(fields, 1, 0.f)), osg::Vec3f(1, 0, 0),
                                      osg::DegreesToRadians(number(fields, 2, 0.f)), osg::Vec3f(0, 1, 0),
                                      osg::DegreesToRadians(number(fields, 3, 0.f)), osg::Vec3f(0, 0, 1));
                bone.shift = osg::Vec3f(number(fields, 4, 0.f), number(fields, 5, 0.f), number(fields, 6, 0.f));
                pose.bones.push_back(bone);
            }
            if (pose.bones.empty())
                return true;
            std::string who = Misc::StringUtils::lowerCase(joinFrom(tokens, 3));
            LocalPlayer *self = Main::get().getLocalPlayer();
            if (who.empty() || (self && Misc::StringUtils::ciEqual(self->npc.mName, who)))
            {
                who.clear();
                pose.local = true;
            }
            auto old = poses.find(who);
            if (old != poses.end())
                releasePose(old->second);
            poses[who] = pose;
            return true;
        }

        if (verb == "boostfx")
        {
            stopFlames(ownFlameSet, ownFlames, MWMechanics::getPlayer());
            ownFlames = FlameSpec();
            if (tokens.size() > 3 && state.mode == Mode::Driver)
                ownFlames = parseFlames(tokens, 2);
            return true;
        }

        if (verb == "boostfxfor")
        {
            if (tokens.size() < 3 || Misc::StringUtils::ciEqual(tokens[2], "off"))
            {
                for (auto &entry : remoteFlameSets)
                    releaseFlames(entry.second);
                remoteFlameSets.clear();
                remoteFlames.clear();
                return true;
            }
            FlameSpec spec = parseFlames(tokens, 4);
            spec.speed = number(tokens, 3, 900.f);
            if (!spec.nodes.empty())
                remoteFlames[Misc::StringUtils::lowerCase(tokens[2])] = spec;
            return true;
        }

        if (verb == "turretfor")
        {
            if (tokens.size() < 3)
                return true;
            if (Misc::StringUtils::ciEqual(tokens[2], "off"))
            {
                std::string who = Misc::StringUtils::lowerCase(joinFrom(tokens, 3));
                for (auto entry = remoteTurrets.begin(); entry != remoteTurrets.end();)
                    if (who.empty() || entry->first == who)
                    {
                        releaseTurret(entry->second);
                        entry = remoteTurrets.erase(entry);
                    }
                    else
                        ++entry;
                return true;
            }
            std::string names = joinFrom(tokens, 3);
            size_t bar = names.find('|');
            if (bar == std::string::npos || bar == 0 || bar + 1 >= names.size())
                return true;
            std::string driver = Misc::StringUtils::lowerCase(names.substr(0, bar));
            auto old = remoteTurrets.find(driver);
            if (old != remoteTurrets.end())
                releaseTurret(old->second);
            RemoteTurret turret;
            turret.node = tokens[2];
            std::replace(turret.node.begin(), turret.node.end(), '_', ' ');
            turret.aimer = names.substr(bar + 1);
            remoteTurrets[driver] = turret;
            return true;
        }

        if (verb == "hitboxfor")
        {
            if (tokens.size() < 6)
            {
                hitVolumes.clear();
                return true;
            }
            hitVolumes[Misc::StringUtils::lowerCase(tokens[2])] = osg::Vec3f(
                osg::clampBetween(number(tokens, 3, 0.f), 1.f, 5000.f),
                osg::clampBetween(number(tokens, 4, 0.f), 1.f, 5000.f),
                osg::clampBetween(number(tokens, 5, 0.f), 1.f, 5000.f));
            return true;
        }

        // mm radio <volume 0..1> <http address[|spare address...]>: play an internet radio station (or an .m3u/.pls that names one) as quiet
        // music, in place of the game's own; mm radio volume <0..1>: change how loud; mm radio off: fade it out
        if (verb == "radio")
        {
            const std::string what = tokens.size() > 2 ? Misc::StringUtils::lowerCase(tokens[2]) : "off";
            if (what == "off")
                radioWanted = false;
            else if (what == "volume")
                radioVolume = osg::clampBetween(number(tokens, 3, 0.25f), 0.f, 1.f);
            else if (tokens.size() > 3)
            {
                radioVolume = osg::clampBetween(number(tokens, 2, 0.25f), 0.f, 1.f);
                if (!radio || radio->getUrl() != tokens[3])
                {
                    dropRadio();
                    radio = std::make_shared<RadioStream>(tokens[3]);
                }
                radioWanted = true;
            }
            return true;
        }

        // mm journal on|off|clear|q ...|s ...|drop <id>: the better journal book and what the server tells it
        // (JournalPlus.hpp). The text after the sub-verb is taken whole, so names and text keep their spaces.
        if (verb == "journal")
        {
            const std::string what = tokens.size() > 2 ? Misc::StringUtils::lowerCase(tokens[2]) : "";
            std::string rest;
            std::string::size_type at = command.find(tokens.size() > 2 ? tokens[2] : std::string("journal"), command.find("journal") + 7);
            if (tokens.size() > 2 && at != std::string::npos)
                rest = command.substr(at + tokens[2].size());
            JournalPlus::handle(what, rest);
            return true;
        }

        // mm drunk <0..1>: the view sways and rolls, and walking weaves, more the higher it is (0 = sober)
        if (verb == "drunk")
        {
            drunkTarget = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 1.f);
            return true;
        }

        if (verb == "shake")
        {
            shakeStrength = osg::DegreesToRadians(osg::clampBetween(number(tokens, 2, 2.f), 0.f, 15.f));
            shakeTime = shakeLeft = osg::clampBetween(number(tokens, 3, 0.6f), 0.05f, 10.f);
            return true;
        }

        if (verb == "impact")
        {
            impactAmmo.clear();
            for (size_t i = 2; i < tokens.size(); ++i)
                if (!Misc::StringUtils::ciEqual(tokens[i], "off"))
                    impactAmmo.insert(Misc::StringUtils::lowerCase(tokens[i]));
            return true;
        }

        if (verb == "jump")
        {
            state.jumpHeight = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 6000.f);
            state.jumpGroup = tokens.size() > 3 && tokens[3] != "-" ? tokens[3] : std::string();
            if (state.mode == Mode::Driver)
                MWPhysics::setPlayerGravity(osg::clampBetween(number(tokens, 4, 1.f), 0.2f, 10.f));
            return true;
        }

        if (verb == "reach")
        {
            // mm reach <units> [height]: the driver's melee swings reach this far ahead of the vehicle, from this
            // height above its feet (a sword the size of a house should hit what it visibly sweeps). 0 = stock reach
            state.meleeReach = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 8000.f);
            state.meleeHeight = osg::clampBetween(number(tokens, 3, 0.f), 0.f, 8000.f);
            // third token: arc in degrees. With an arc every hostile actor inside the sweep is struck (see getMeleeSweep)
            state.meleeArc = osg::clampBetween(number(tokens, 4, 0.f), 0.f, 360.f);
            return true;
        }

        if (verb == "climb")
        {
            // mm climb <height>: blocked by something up to this tall, the driven vehicle steps onto it (0 = off)
            state.climb = osg::clampBetween(number(tokens, 2, 0.f), 0.f, 4000.f);
            // further words: refIds it never climbs onto (a tower with no way down)
            state.climbNever.clear();
            for (size_t i = 3; i < tokens.size(); ++i)
                state.climbNever.insert(Misc::StringUtils::lowerCase(tokens[i]));
            return true;
        }

        if (verb == "slope")
        {
            // mm slope <degrees>: the steepest ground the driven vehicle walks on (the game's own limit is 49)
            if (state.mode == Mode::Driver)
                MWPhysics::setPlayerMaxSlope(osg::clampBetween(number(tokens, 2, 49.f), 20.f, 85.f));
            return true;
        }

        if (verb == "step")
        {
            // mm step <units>: how tall an obstacle the driven vehicle steps onto (the 7th drive number), changed live
            if (state.mode == Mode::Driver)
            {
                state.step = osg::clampBetween(number(tokens, 2, 120.f), 0.f, 4000.f);
                MWPhysics::setPlayerStepSizeUp(state.step);
            }
            return true;
        }

        if (verb == "rise")
        {
            // mm rise <units>: lift the vehicle view along the camera's up axis; sent after drive or gunner
            if (MWRender::Camera *camera = getCamera())
                camera->setVehicleRise(number(tokens, 2, 0.f));
            return true;
        }

        if (verb == "fire")
        {
            state.launchOffsets.clear();
            state.nextLaunch = 0;
            for (size_t i = 2; i + 2 < tokens.size(); i += 3)
                state.launchOffsets.emplace_back(number(tokens, i, 0.f), number(tokens, i + 1, 0.f), number(tokens, i + 2, 0.f));
            return true;
        }

        if (verb == "anim")
        {
            if (tokens.size() > 2)
            {
                std::string group = Misc::StringUtils::lowerCase(tokens[2]);
                if (state.animation && state.oneShotGroup == group)
                    state.animation->disable(group);
                playGroup(group, false, 1.f);
                // Pose it now: the group shows its first frame this frame
                if (state.animation)
                    state.animation->runAnimation(0.f);
            }
            return true;
        }

        // mm bar <fraction 0..1> [colour] [tooltip text]   /   mm bar off
        if (verb == "bar")
        {
            MWBase::WindowManager *windows = MWBase::Environment::get().getWindowManager();
            extraBarShown = tokens.size() > 2 && !Misc::StringUtils::ciEqual(tokens[2], "off");
            if (extraBarShown)
                windows->setExtraBar(true, number(tokens, 2, 0.f),
                    tokens.size() > 3 ? Misc::StringUtils::lowerCase(tokens[3]) : "amber", joinFrom(tokens, 4));
            else
                windows->setExtraBar(false, 0.f, "", "");
            return true;
        }

        if (verb == "hud")
        {
            std::string text = joinFrom(tokens, 2);
            setHud(Misc::StringUtils::ciEqual(text, "off") ? "" : text);
            return true;
        }

        if (verb == "off")
        {
            leaveVehicle();
            return true;
        }

        // mm cam <seconds> <x y z tx ty tz> [...]     absolute world positions
        // mm camrel <seconds> <x y z tx ty tz> [...]  relative to the player (x right, y forward, z up)
        // mm cam off
        if (verb == "cam" || verb == "camrel")
        {
            if (tokens.size() > 2 && Misc::StringUtils::ciEqual(tokens[2], "off"))
            {
                stopCamera();
                return true;
            }
            osg::Vec3d origin;
            osg::Quat turn;
            if (verb == "camrel")
            {
                MWWorld::Ptr player = MWMechanics::getPlayer();
                if (!player.isEmpty())
                {
                    origin = player.getRefData().getPosition().asVec3();
                    turn = osg::Quat(player.getRefData().getPosition().rot[2], osg::Vec3d(0, 0, -1));
                }
            }
            cutscene.keys.clear();
            cutscene.duration = number(tokens, 2, 0.f);
            for (size_t i = 3; i + 5 < tokens.size(); i += 6)
            {
                CameraKey key;
                key.position = osg::Vec3d(number(tokens, i, 0.f), number(tokens, i + 1, 0.f), number(tokens, i + 2, 0.f));
                key.target = osg::Vec3d(number(tokens, i + 3, 0.f), number(tokens, i + 4, 0.f), number(tokens, i + 5, 0.f));
                if (verb == "camrel")
                {
                    key.position = origin + turn * key.position;
                    key.target = origin + turn * key.target;
                }
                cutscene.keys.push_back(key);
            }
            cutscene.time = 0.f;
            cutscene.active = !cutscene.keys.empty();
            return true;
        }

        // mm letterbox on [fraction] / mm letterbox off
        if (verb == "letterbox")
        {
            bool on = tokens.size() < 3 || !Misc::StringUtils::ciEqual(tokens[2], "off");
            cutscene.letterboxTarget = on ? std::max(0.f, std::min(0.25f, number(tokens, 3, 0.12f))) : 0.f;
            return true;
        }

        // mm say <seconds> <text>
        if (verb == "say")
        {
            showSubtitle(joinFrom(tokens, 3), number(tokens, 2, 4.f));
            return true;
        }

        // Unknown "mm" command from a newer server: ignore it quietly
        return true;
    }

    // One chaingun round: from the muzzle towards the aim point with a little spread. Whatever it reaches first takes
    // the hit through the game's own attack path (packets, crime and aggro as for any weapon)
    void fireChaingunRound(const osg::Vec3f &muzzle, const osg::Vec3f &aim)
    {
        MWWorld::World *world = getWorldImp();
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (!world || player.isEmpty())
            return;
        osg::Vec3f direction = aim - muzzle;
        if (direction.normalize() < 1.f)
            return;
        const float spread = std::tan(osg::DegreesToRadians(state.gunSpread));
        direction += scatter(spread * 0.5f);
        direction.normalize();
        osg::Vec3f end = muzzle + direction * state.gunRange;
        MWPhysics::RayCastingResult hit = world->getRayCasting()->castRay(muzzle, end, player);
        MWWorld::Ptr victim = hit.mHit ? hit.mHitObject : MWWorld::Ptr();
        osg::Vec3f landed = hit.mHit ? hit.mHitPos : end;
        // another player's vehicle is hit through its enlarged volume (mm hitboxfor), if that is nearer
        {
            MWWorld::Ptr volumeTarget;
            osg::Vec3f volumePoint;
            float reach = hit.mHit ? (hit.mHitPos - muzzle).length() : state.gunRange;
            if (CustomClient::findHitVolumeAlong(muzzle, direction, reach, volumeTarget, volumePoint))
            {
                victim = volumeTarget;
                landed = volumePoint;
            }
        }
        drawRound(muzzle, landed, hit.mHit || !victim.isEmpty());
        if (victim.isEmpty() || victim == player || !victim.getClass().isActor())
            return;
        if (victim.getClass().getCreatureStats(victim).isDead())
            return;

        float damage = state.gunMin + (state.gunMax - state.gunMin) * Misc::Rng::rollClosedProbability();
        MWWorld::Ptr weapon;
        if (player.getClass().hasInventoryStore(player))
        {
            MWWorld::InventoryStore &inventory = player.getClass().getInventoryStore(player);
            MWWorld::ContainerStoreIterator slot = inventory.getSlot(MWWorld::InventoryStore::Slot_CarriedRight);
            if (slot != inventory.end() && slot->getTypeName() == typeid(ESM::Weapon).name())
                weapon = *slot;
        }
        mwmp::Attack *attack = MechanicsHelper::getLocalAttack(player);
        if (attack)
        {
            attack->type = mwmp::Attack::RANGED;
            attack->isHit = true;
            attack->success = true;
            attack->attackStrength = 1.f;
            attack->rangedWeaponId = weapon.isEmpty() ? std::string() : weapon.getCellRef().getRefId();
            attack->rangedAmmoId.clear();
            attack->applyWeaponEnchantment = false;
            attack->applyAmmoEnchantment = false;
            attack->hitPosition = MechanicsHelper::getPositionFromVector(landed);
            MechanicsHelper::assignAttackTarget(attack, victim);
        }
        victim.getClass().onHit(victim, damage, true, weapon, player, landed, true);
        if (mwmp::LocalPlayer *local = mwmp::Main::get().getLocalPlayer())
            local->updateAttackOrCast();   // one attack packet per round that lands
    }

    void updateChaingun(float dt)
    {
        if (state.gunRate <= 0.f || !state.armed)
            return;
        MWWorld::World *world = getWorldImp();
        MWRender::Camera *camera = getCamera();
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (!world || !camera || player.isEmpty())
            return;
        const bool want = state.gunHeld && !MWBase::Environment::get().getWindowManager()->isGuiMode();
        if (!want)
        {
            if (state.gunFiring)
                stopChaingun();
            return;
        }
        if (!state.gunFiring)
        {
            state.gunFiring = true;
            state.gunSpin = 0.f;
            state.gunClock = 0.f;
            if (!state.gunSound.empty())
                MWBase::Environment::get().getSoundManager()->playSound3D(player, state.gunSound, 1.f, 1.f,
                    MWSound::Type::Sfx, MWSound::PlayMode::Loop);
            if (state.gunReport)
                chatQueue.push_back("/mmgun 1");
        }
        // the vehicle's own barrels turn for as long as the trigger is held
        if (state.mode == Mode::Driver && state.animation && !state.gunGroup.empty()
            && state.animation->hasAnimation(state.gunGroup) && !state.animation->isPlaying(state.gunGroup))
            playGroup(state.gunGroup, false, 1.f);
        // a short spin-up before the first round
        state.gunSpin += dt;
        if (state.gunSpin < 0.18f)
            return;
        state.gunClock += dt;
        const float period = 1.f / state.gunRate;
        int rounds = 0;
        while (state.gunClock >= period && rounds < 4)
        {
            state.gunClock -= period;
            rounds++;
            // muzzle: the next mm fire point on the vehicle, turned with it
            osg::Vec3f base = player.getRefData().getPosition().asVec3();
            float yaw = player.getRefData().getPosition().rot[2];
            if (state.mode == Mode::Gunner)
                if (!findDrawn(state.driverName, base, yaw))
                    findDriver(state.driverName, base, yaw);
            osg::Vec3f offset(0.f, 0.f, state.height);
            if (!state.launchOffsets.empty())
                offset = state.launchOffsets[state.gunBarrel++ % state.launchOffsets.size()];
            osg::Vec3f muzzle = base + osg::Quat(yaw, osg::Vec3f(0, 0, -1)) * offset;
            // aim: whatever is under the crosshair
            osg::Vec3d focal, cameraPos;
            camera->getPosition(focal, cameraPos);
            osg::Quat look = osg::Quat(camera->getVehicleLookPitch(), osg::Vec3d(1, 0, 0))
                * osg::Quat(camera->getVehicleLookYaw(), osg::Vec3d(0, 0, 1));
            osg::Vec3f forward = look * osg::Vec3f(0, 1, 0);
            osg::Vec3f from = cameraPos;
            osg::Vec3f to = from + forward * 20000.f;
            MWPhysics::RayCastingResult sight = world->getRayCasting()->castRay(from, to, player);
            osg::Vec3f aim = sight.mHit ? sight.mHitPos : to;
            if ((aim - muzzle) * forward < 400.f)
                aim = muzzle + forward * 2000.f;
            fireChaingunRound(muzzle, aim);
        }
        if (state.gunClock > period)
            state.gunClock = 0.f;
    }

    // Other players' chainguns: tracers along the aimer's facing and the gun's sound, from their vehicle
    void updateRemoteGuns(float dt)
    {
        MWWorld::World *world = getWorldImp();
        if (!world)
            return;
        for (auto &entry : remoteGuns)
        {
            RemoteGun &gun = entry.second;
            osg::Vec3f driverAt, aimerAt;
            float driverYaw = 0.f, aimYaw = 0.f;
            MWWorld::Ptr driverPtr;
            if (!findDrawn(entry.first, driverAt, driverYaw, &driverPtr))
                continue;
            mwmp::DedicatedPlayer *other = mwmp::PlayerList::getPlayer(driverPtr);
            if (!other || other->creatureRefId.empty())
                continue;
            const std::string refId = Misc::StringUtils::lowerCase(other->creatureRefId);
            const RemoteGunSpec *spec = nullptr;
            for (const auto &known : remoteGunSpecs)
                if (refId.compare(0, known.first.size(), known.first) == 0)
                    spec = &known.second;
            if (!spec)
                continue;
            if (!gun.sounding && !spec->sound.empty())
            {
                gun.sound = spec->sound;
                gun.sounding = true;
                MWBase::Environment::get().getSoundManager()->playSound3D(driverPtr, gun.sound, 1.f, 1.f,
                    MWSound::Type::Sfx, MWSound::PlayMode::Loop);
            }
            if (!findDrawn(gun.aimer, aimerAt, aimYaw))
                aimYaw = driverYaw;
            gun.clock += dt;
            const float period = 1.f / spec->rate;
            int rounds = 0;
            while (gun.clock >= period && rounds < 4)
            {
                gun.clock -= period;
                rounds++;
                osg::Vec3f muzzle = driverAt + osg::Quat(driverYaw, osg::Vec3f(0, 0, -1)) * spec->muzzle;
                osg::Vec3f direction = osg::Quat(aimYaw, osg::Vec3f(0, 0, -1)) * osg::Vec3f(0, 1, 0) + scatter(0.02f);
                direction.normalize();
                osg::Vec3f end = muzzle + direction * spec->range;
                MWPhysics::RayCastingResult hit = world->getRayCasting()->castRay(muzzle, end, driverPtr);
                drawRound(muzzle, hit.mHit ? hit.mHitPos : end, hit.mHit);
            }
            if (gun.clock > period)
                gun.clock = 0.f;
        }
    }

    bool CustomClient::isRadioPlaying()
    {
        return radio && radioWanted && radio->isPlaying();
    }

    void CustomClient::update(float dt)
    {
        updateRadio(dt);

        // mm pose: keep each posed player's bones turned; the local player's pose ends when they move
        for (auto entry = poses.begin(); entry != poses.end();)
        {
            Pose &pose = entry->second;
            MWWorld::Ptr posed;
            osg::Vec3f at;
            float yaw = 0.f;
            bool found = false;
            if (pose.local)
            {
                posed = MWMechanics::getPlayer();
                found = !posed.isEmpty();
                if (found)
                    at = posed.getRefData().getPosition().asVec3();
            }
            else
                found = findDrawn(entry->first, at, yaw, &posed);
            if (pose.local && found)
            {
                // the server's own move onto the seat can arrive just after the pose: only moving later counts
                pose.age += dt;
                if (!pose.hasStart || pose.age < 1.f)
                {
                    pose.start = at;
                    pose.hasStart = true;
                }
                else if ((at - pose.start).length2() > 12.f * 12.f)
                {
                    releasePose(pose);
                    entry = poses.erase(entry);
                    chatQueue.push_back("/mmstand");
                    continue;
                }
            }
            osg::Node *base = found ? posed.getRefData().getBaseNode() : nullptr;
            if (base != pose.base || (base && pose.applied.empty()))
            {
                const bool changed = base != pose.base;
                releasePose(pose);
                pose.base = base;
                if (base)
                    for (const PoseBone &bone : pose.bones)
                    {
                        SceneUtil::FindByNameVisitor find(bone.name);
                        base->accept(find);
                        if (!find.mFoundNode)
                            continue;
                        osg::ref_ptr<PoseCallback> callback = new PoseCallback;
                        callback->mTurn = bone.turn;
                        callback->mShift = bone.shift;
                        find.mFoundNode->addUpdateCallback(callback);
                        pose.applied.emplace_back(find.mFoundNode, callback);
                    }
                if (changed)
                    LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: pose on %s, %d of %d bones found",
                    pose.local ? "self" : entry->first.c_str(), static_cast<int>(pose.applied.size()),
                    static_cast<int>(pose.bones.size()));
            }
            pose.weight = std::min(1.f, pose.weight + dt * 3.5f);
            for (auto &applied : pose.applied)
            {
                applied.second->mWeight = pose.weight;
                // The engine re-adds its animation controllers whenever the playing groups change, which would put
                // them after this callback and undo the pose: keep ours last
                applied.first->removeUpdateCallback(applied.second);
                applied.first->addUpdateCallback(applied.second);
            }
            ++entry;
        }

        // mm turretfor: guns on other players' vehicles follow their gunner's aim
        for (auto &entry : remoteTurrets)
        {
            RemoteTurret &turret = entry.second;
            osg::Vec3f driverAt, aimerAt;
            float driverYaw = 0.f, aimYaw = 0.f;
            MWWorld::Ptr driverPtr;
            LocalPlayer *self = Main::get().getLocalPlayer();
            if (self && Misc::StringUtils::ciEqual(self->npc.mName, entry.first))
                continue;   // this player's own vehicle is mm turret
            osg::Node *base = nullptr;
            if (findDrawn(entry.first, driverAt, driverYaw, &driverPtr))
                base = driverPtr.getRefData().getBaseNode();
            if (base != turret.base || (base && !turret.bone))
            {
                releaseTurret(turret);
                turret.base = base;
                if (base)
                {
                    SceneUtil::FindByNameVisitor find(turret.node);
                    base->accept(find);
                    if (find.mFoundNode)
                    {
                        turret.bone = find.mFoundNode;
                        turret.callback = new TurretCallback;
                        turret.bone->addUpdateCallback(turret.callback);
                    }
                }
            }
            if (!turret.callback)
                continue;
            if (self && Misc::StringUtils::ciEqual(self->npc.mName, turret.aimer))
            {
                MWRender::Camera *view = getCamera();
                aimYaw = view ? -view->getVehicleLookYaw() : driverYaw;
            }
            else if (!findDrawn(turret.aimer, aimerAt, aimYaw))
                aimYaw = driverYaw;
            turret.callback->mAngle = aimYaw - driverYaw;
        }

        updateStreaks(dt);
        updateRemoteGuns(dt);

        // mm boostfxfor: thruster flames on other players' vehicles
        if (!remoteFlames.empty() && dt > 0.f)
        {
            MWWorld::World *flameWorld = getWorldImp();
            std::set<std::string> seen;
            for (const auto &guid : mwmp::PlayerList::getPlayerGuids())
            {
                mwmp::DedicatedPlayer *other = mwmp::PlayerList::getPlayer(guid);
                if (!other || other->creatureRefId.empty())
                    continue;
                MWWorld::Ptr ptr = other->getPtr();
                if (ptr.isEmpty() || !ptr.isInCell() || !ptr.getRefData().getBaseNode())
                    continue;
                std::string refId = Misc::StringUtils::lowerCase(other->creatureRefId);
                const FlameSpec *spec = nullptr;
                for (const auto &entry : remoteFlames)
                    if (refId.compare(0, entry.first.size(), entry.first) == 0)
                        spec = &entry.second;
                if (!spec)
                    continue;
                std::string name = Misc::StringUtils::lowerCase(other->npc.mName);
                seen.insert(name);
                FlameSet &set = remoteFlameSets[name];
                osg::Vec3f at = ptr.getRefData().getPosition().asVec3();
                if (set.hasLast)
                {
                    osg::Vec3f moved = at - set.last;
                    moved.z() = 0.f;
                    set.speed += (moved.length() / dt - set.speed) * std::min(1.f, dt * 6.f);
                }
                set.last = at;
                set.hasLast = true;
                bool lit = set.speed > spec->speed || (flameWorld && !flameWorld->isOnGround(ptr));
                driveFlames(set, *spec, ptr.getRefData().getBaseNode(), ptr, lit, dt);
            }
            for (auto entry = remoteFlameSets.begin(); entry != remoteFlameSets.end();)
                if (!seen.count(entry->first))
                {
                    releaseFlames(entry->second);
                    entry = remoteFlameSets.erase(entry);
                }
                else
                    ++entry;
        }

        if (state.eyeAlign > 0.f)
            state.eyeAlign -= dt;
        if (fallFreeTime > 0.f)
            fallFreeTime -= dt;

        // mm shake: a few mixed frequencies, fading out; mm drunk: a slow sway and roll on top
        if (drunkNow < drunkTarget)
            drunkNow = std::min(drunkTarget, drunkNow + dt * 0.25f);
        else if (drunkNow > drunkTarget)
            drunkNow = std::max(drunkTarget, drunkNow - dt * 0.25f);
        const bool swaying = drunkNow > 0.001f;
        if (shakeLeft > 0.f || swaying || drunkApplied)
        {
            osg::Vec3f offset;
            if (shakeLeft > 0.f)
            {
                shakeLeft -= dt;
                shakeClock += dt;
                if (shakeLeft > 0.f)
                {
                    float fade = shakeLeft / shakeTime;
                    float amount = shakeStrength * fade * fade;
                    float t = shakeClock;
                    offset = osg::Vec3f(
                        amount * (std::sin(t * 61.f) * 0.6f + std::sin(t * 113.f + 1.3f) * 0.4f),
                        amount * (std::sin(t * 53.f + 0.7f) * 0.6f + std::sin(t * 97.f + 2.1f) * 0.4f),
                        amount * 0.5f * std::sin(t * 71.f + 0.4f));
                }
            }
            if (swaying)
            {
                // nothing until tipsy, then growing faster than the reading: up to 4 degrees of nod, 6 of drift
                // and 11 of roll, each on two slow waves that never quite line up
                drunkClock += dt;
                const float t = drunkClock;
                const float amount = drunkNow * std::sqrt(drunkNow);
                offset += osg::Vec3f(
                    osg::DegreesToRadians(4.f) * amount * (std::sin(t * 0.83f) * 0.7f + std::sin(t * 1.91f + 0.6f) * 0.3f),
                    osg::DegreesToRadians(6.f) * amount * (std::sin(t * 0.57f + 1.1f) * 0.7f + std::sin(t * 1.37f) * 0.3f),
                    osg::DegreesToRadians(11.f) * amount * (std::sin(t * 0.71f + 2.3f) * 0.75f + std::sin(t * 1.63f + 0.9f) * 0.25f));
            }
            if (MWRender::Camera *shaken = getCamera())
                shaken->setShake(offset);
            drunkApplied = swaying;
        }

        // mm gun recoil settling back
        if (gunRecover > 0.f && dt > 0.f)
        {
            float back = std::min(gunRecover, std::max(gunRecover * dt * 9.f, 0.0005f));
            gunRecover -= back;
            MWWorld::Ptr shooter = MWMechanics::getPlayer();
            if (MWWorld::World *w = getWorldImp())
                if (!shooter.isEmpty())
                {
                    const ESM::Position &at = shooter.getRefData().getPosition();
                    w->rotateObject(shooter, at.rot[0] + back, at.rot[1], at.rot[2]);
                }
        }

        while (!echoQueue.empty())
        {
            ObjectList *objectList = Main::get().getNetworking()->getObjectList();
            objectList->reset();
            objectList->packetOrigin = mwmp::CLIENT_CONSOLE;
            objectList->consoleCommand = echoQueue.front();
            objectList->cell = Main::get().getLocalPlayer()->cell;
            objectList->sendConsoleCommand();
            echoQueue.pop_front();
        }

        // the better journal was just opened: ask the server for fresh quest notes (it answers with mm journal lines)
        if (JournalPlus::takeRefreshRequest())
            chatQueue.push_back("/mmjournal");

        while (!chatQueue.empty())
        {
            LocalPlayer *localPlayer = Main::get().getLocalPlayer();
            Networking *networking = Main::get().getNetworking();
            if (localPlayer && networking)
            {
                localPlayer->chatMessage = chatQueue.front();
                networking->getPlayerPacket(ID_CHAT_MESSAGE)->setPlayer(localPlayer);
                networking->getPlayerPacket(ID_CHAT_MESSAGE)->Send();
            }
            chatQueue.pop_front();
        }

        updateCutscene(dt);

        if (state.mode == Mode::None)
            return;

        MWRender::Camera *camera = getCamera();
        state.autoClock += dt;
        updateChaingun(dt);

        // Boost and surge should feel like something: the chase camera drops back and the view widens, eased
        {
            state.boostHeld += dt;
            bool pushing = state.mode == Mode::Driver && state.smoothedSpeed > 60.f
                && (state.boostHeld < 0.15f || (state.surgeTime > 0.f && state.surgeSpeed > 1.05f));
            // one log line per press, so "boost did nothing" can be checked afterwards
            bool held = state.mode == Mode::Driver && state.boostHeld < 0.15f;
            if (held != state.boostLogged)
            {
                state.boostLogged = held;
                LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: boost %s at ground speed %.0f (x%.2f)",
                    held ? "on" : "off", state.smoothedSpeed, state.boost);
            }
            float before = state.boostBlend;
            state.boostBlend += ((pushing ? 1.f : 0.f) - state.boostBlend) * std::min(1.f, dt * (pushing ? 4.f : 2.5f));
            if (state.boostBlend < 0.003f)
                state.boostBlend = 0.f;
            if (state.boostBlend != before)
            {
                if (camera)
                    camera->setVehicleBoost(state.boostBlend);
                if (MWWorld::World *w = getWorldImp())
                {
                    if (state.boostBlend > 0.f)
                        w->getRenderingManager()->overrideFieldOfView(
                            Settings::Manager::getFloat("field of view", "Camera") + 14.f * state.boostBlend);
                    else
                        w->getRenderingManager()->resetFieldOfView();
                }
            }
        }
        if (state.surgeTime > 0.f)
            state.surgeTime -= dt;

        // A vehicle with weapons keeps them readied: a click is always a shot, never a spell or an empty swing because
        // the player bumped the ready-magic or sheathe key
        if (state.mode != Mode::None && !state.armed)
        {
            // mm armed 0: this seat has no weapon (a driver with a gunner aboard), so a click does nothing at all
            if (MWWorld::World *w = getWorldImp())
            {
                MWWorld::Player &controls = w->getPlayer();
                if (controls.getDrawState() != MWMechanics::DrawState_Nothing)
                    controls.setDrawState(MWMechanics::DrawState_Nothing);
            }
        }
        else if (state.mode == Mode::Driver || !state.launchOffsets.empty())
        {
            if (MWWorld::World *w = getWorldImp())
            {
                MWWorld::Player &controls = w->getPlayer();
                if (controls.getDrawState() != MWMechanics::DrawState_Weapon)
                    controls.setDrawState(MWMechanics::DrawState_Weapon);
            }
        }

        if (state.mode == Mode::Driver)
        {
            if (!state.animation && !state.model.empty())
                createVisual();
            updateVisual(dt);
            reportBlocked(dt);
            if (!ownFlames.nodes.empty())
            {
                MWWorld::Ptr driver = MWMechanics::getPlayer();
                MWWorld::World *flameWorld = getWorldImp();
                bool lit = (state.boostHeld < 0.15f && state.smoothedSpeed > 60.f) || state.surgeTime > 0.f
                    // in the air after a jump (a vehicle that cannot jump, or one standing in water, is not thrusting)
                    || (state.jumpHeight > 0.f && flameWorld && !driver.isEmpty() && !flameWorld->isOnGround(driver)
                        && !flameWorld->isSwimming(driver) && !flameWorld->isWading(driver));
                driveFlames(ownFlameSet, ownFlames, state.node, driver, lit, dt);
            }
        }
        else if (state.mode == Mode::Gunner && camera)
        {
            osg::Vec3f driverPos;
            float yaw = 0.f;
            if (state.hasEye)
                ;   // the seat view is placed after physics, exactly on the vehicle
            else if (findDriver(state.driverName, driverPos, yaw))
                camera->setVehicleFocus(true, driverPos);
            else
                camera->setVehicleFocus(false);
        }

        // Keep the player's own body hidden; the engine can reset its node when equipment changes
        setBodyHidden(true);
        if (state.hud && !state.hudText.empty())
            setHud(state.hudText);
    }

    // ---- Custom screens ----
    namespace
    {
        MyGUI::Widget *screenPanel = nullptr;
    }

    std::string CustomClient::prepareScreen(const std::string &label)
    {
        closeScreen();
        if (label.compare(0, 4, "@mm:") != 0)
            return label;

        size_t newline = label.find('\n');
        std::string header = label.substr(4, newline == std::string::npos ? std::string::npos : newline - 4);
        std::string body = newline == std::string::npos ? "" : label.substr(newline + 1);

        std::string image, title;
        std::istringstream fields(header);
        std::string field;
        while (std::getline(fields, field, ';'))
        {
            size_t eq = field.find('=');
            if (eq == std::string::npos)
                continue;
            std::string key = Misc::StringUtils::lowerCase(field.substr(0, eq));
            std::string value = field.substr(eq + 1);
            if (key == "image")
                image = value;
            else if (key == "title")
                title = value;
        }

        MyGUI::IntSize view = MyGUI::RenderManager::getInstance().getViewSize();
        int width = std::min(view.width * 2 / 3, 900);
        int imageHeight = image.empty() ? 0 : width / 2;
        int titleHeight = title.empty() ? 0 : 44;
        int height = imageHeight + titleHeight + 16;
        int top = std::max(10, view.height / 2 - height - 60);

        screenPanel = MyGUI::Gui::getInstance().createWidget<MyGUI::Widget>("FullBlackBG",
            MyGUI::IntCoord((view.width - width) / 2, top, width, height), MyGUI::Align::Default, "Popup");
        screenPanel->setNeedMouseFocus(false);
        screenPanel->setAlpha(0.9f);

        if (!title.empty())
        {
            MyGUI::TextBox *titleBox = screenPanel->createWidget<MyGUI::TextBox>("SandText",
                MyGUI::IntCoord(8, 6, width - 16, titleHeight - 8), MyGUI::Align::Default);
            titleBox->setTextAlign(MyGUI::Align::Center);
            titleBox->setFontHeight(28);
            titleBox->setCaption(MyGUI::UString(title));
            titleBox->setNeedMouseFocus(false);
        }
        if (!image.empty())
        {
            std::replace(image.begin(), image.end(), '/', '\\');
            MyGUI::ImageBox *picture = screenPanel->createWidget<MyGUI::ImageBox>("ImageBox",
                MyGUI::IntCoord(8, titleHeight + 8, width - 16, imageHeight), MyGUI::Align::Default);
            picture->setImageTexture(image);
            picture->setNeedMouseFocus(false);
        }

        return body.empty() ? title : body;
    }

    void CustomClient::closeScreen()
    {
        if (screenPanel)
        {
            MyGUI::Gui::getInstance().destroyWidget(screenPanel);
            screenPanel = nullptr;
        }
    }

    void CustomClient::reset()
    {
        closeScreen();
        stopCamera();
        cutscene.letterboxTarget = 0.f;
        leaveVehicle();
        JournalPlus::reset();
        dropRadio();
        extraBarShown = false;   // the HUD itself is already gone when this runs at shutdown
        echoQueue.clear();
        chatQueue.clear();
        remoteShotScales.clear();
        remoteGuns.clear();
        remoteGunSpecs.clear();
        riders.clear();
        guns.clear();
        gunRecover = 0.f;
        hitVolumes.clear();
        for (auto &entry : remoteTurrets)
            releaseTurret(entry.second);
        remoteTurrets.clear();
        for (auto &entry : poses)
            releasePose(entry.second);
        poses.clear();
        for (auto &entry : remoteFlameSets)
            releaseFlames(entry.second);
        remoteFlameSets.clear();
        remoteFlames.clear();
        impactAmmo.clear();
        shakeLeft = 0.f;
        drunkTarget = drunkNow = 0.f;
        drunkApplied = false;
        if (MWRender::Camera *shaken = getCamera())
            shaken->setShake(osg::Vec3f());
    }

    bool CustomClient::isDriving()
    {
        return state.mode == Mode::Driver;
    }

    bool CustomClient::takeFallProtection(float height, float damage)
    {
        bool spared = state.mode == Mode::Driver || fallFree || fallFreeTime > 0.f;
        fallFree = false;
        if (damage > 0.f)
            LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: landed from %.0f, fall damage %.0f %s", height, damage,
                spared ? "spared (vehicle)" : "taken");
        return spared;
    }

    bool CustomClient::isVehicleTarget(const MWWorld::Ptr &victim)
    {
        if (hitVolumes.empty() || victim.isEmpty())
            return false;
        mwmp::DedicatedPlayer *other = mwmp::PlayerList::getPlayer(victim);
        if (!other || other->creatureRefId.empty())
            return false;
        std::string refId = Misc::StringUtils::lowerCase(other->creatureRefId);
        for (const auto &entry : hitVolumes)
            if (refId.compare(0, entry.first.size(), entry.first) == 0)
                return true;
        return false;
    }

    bool CustomClient::isInVehicle()
    {
        return state.mode != Mode::None;
    }

    void CustomClient::afterPhysics()
    {
        MWWorld::World *world = getWorldImp();
        if (!world)
            return;

        // Other players riding someone's vehicle: drawn exactly on their seat (their own position packets lag the
        // vehicle, which made them swim around its shoulders)
        for (const auto &entry : riders)
        {
            osg::Vec3f riderAt, driverAt;
            float riderYaw = 0.f, driverYaw = 0.f;
            MWWorld::Ptr riderPtr;
            mwmp::LocalPlayer *local = mwmp::Main::get().getLocalPlayer();
            if (local && Misc::StringUtils::ciEqual(local->npc.mName, entry.first))
                continue;   // the local player's own seat is mm seat
            if (!findDrawn(entry.first, riderAt, riderYaw, &riderPtr) || !findDrawn(entry.second.driver, driverAt, driverYaw))
                continue;
            osg::Vec3f spot = driverAt + osg::Quat(driverYaw, osg::Vec3f(0, 0, -1)) * entry.second.seat;
            if ((spot - riderAt).length2() > 0.01f)
                world->moveObject(riderPtr, spot.x(), spot.y(), spot.z());
            // A seated rider must not block the vehicle they sit on (the driver ran into their body and wedged)
            if (world->isActorCollisionEnabled(riderPtr))
                world->setActorCollisionMode(riderPtr, false, false);
        }

        if (state.mode != Mode::Gunner || (!state.hasSeat && !state.hasEye))
            return;
        osg::Vec3f driverAt;
        float driverYaw = 0.f;
        if (!findDrawn(state.driverName, driverAt, driverYaw))
            return;
        osg::Quat turn(driverYaw, osg::Vec3f(0, 0, -1));
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (state.hasSeat && !player.isEmpty())
        {
            osg::Vec3f spot = driverAt + turn * state.seat;
            if ((spot - player.getRefData().getPosition().asVec3()).length2() > 0.01f)
                world->moveObject(player, spot.x(), spot.y(), spot.z());
        }
        if (state.hasEye && !player.isEmpty())
        {
            // The gunner's view starts along the vehicle's facing and is carried round when the vehicle turns
            const ESM::Position &own = player.getRefData().getPosition();
            // The camera is turned itself as well as the body: a seated gunner stands still, and the game's camera
            // for a standing third-person player ("standing preview") does not follow the body's facing
            MWRender::Camera *seatView = getCamera();
            if (!state.eyeYawValid || state.eyeAlign > 0.f)
            {
                if (seatView)
                    seatView->setYaw(-driverYaw);
            }
            else if (driverYaw != state.eyeDriverYaw)
            {
                float turned = driverYaw - state.eyeDriverYaw;
                if (turned > osg::PI) turned -= 2.f * osg::PI;
                if (turned < -osg::PI) turned += 2.f * osg::PI;
                if (seatView)
                    seatView->setYaw(seatView->getYaw() - turned);
            }
            state.eyeDriverYaw = driverYaw;
            state.eyeYawValid = true;
        }
        // A seated rider's (hidden) body faces where they look, so other clients can turn the vehicle's gun to
        // their aim; the standing camera does not turn the body by itself
        if (!player.isEmpty())
            if (MWRender::Camera *aimView = getCamera())
            {
                const ESM::Position &own = player.getRefData().getPosition();
                float want = -aimView->getYaw();
                float off = want - own.rot[2];
                while (off > osg::PI) off -= 2.f * osg::PI;
                while (off < -osg::PI) off += 2.f * osg::PI;
                if (std::abs(off) > 0.002f)
                {
                    // Turning the body can drag the camera with it (when the game is not in its standing camera
                    // mode), which turned the view twice per vehicle turn: the camera's own angles are the truth
                    const float keptYaw = aimView->getYaw(), keptPitch = aimView->getPitch();
                    world->rotateObject(player, own.rot[0], own.rot[1], want);
                    aimView->setYaw(keptYaw);
                    aimView->setPitch(keptPitch);
                }
            }

        if (state.hasEye)
            if (MWRender::Camera *camera = getCamera())
            {
                osg::Vec3f eye = driverAt + turn * state.eye;
                camera->setVehicleFocus(true, osg::Vec3d(eye.x(), eye.y(), eye.z() - state.height));
            }
    }

    bool CustomClient::getMeleeReach(float &reach, float &height)
    {
        if (state.mode != Mode::Driver || state.meleeReach <= 0.f)
            return false;
        reach = state.meleeReach;
        height = state.meleeHeight;
        return true;
    }

    bool CustomClient::getMeleeSweep(std::vector<MWWorld::Ptr> &out)
    {
        if (state.mode != Mode::Driver || state.meleeReach <= 0.f || state.meleeArc <= 0.f)
            return false;
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (player.isEmpty())
            return false;
        const ESM::Position &at = player.getRefData().getPosition();
        const osg::Vec3f feet = at.asVec3();
        const osg::Vec3f forward = osg::Quat(at.rot[2], osg::Vec3f(0, 0, -1)) * osg::Vec3f(0, 1, 0);
        const float cosHalf = std::cos(osg::DegreesToRadians(state.meleeArc) * 0.5f);
        const float top = state.meleeHeight + 800.f;
        std::vector<MWWorld::Ptr> nearby;
        MWBase::Environment::get().getMechanicsManager()->getActorsInRange(feet, state.meleeReach + top, nearby);
        for (const MWWorld::Ptr &actor : nearby)
        {
            if (actor == player || actor.isEmpty() || !actor.getClass().isActor())
                continue;
            if (mwmp::PlayerList::isDedicatedPlayer(actor))
                continue;   // other players only when aimed at (the crosshair test, and their vehicle's hit volume)
            const MWMechanics::CreatureStats &stats = actor.getClass().getCreatureStats(actor);
            if (stats.isDead())
                continue;
            // Townsfolk and guards in the arc are spared: only what is fighting, or would attack on sight
            if (!stats.getAiSequence().isInCombat() && stats.getAiSetting(MWMechanics::CreatureStats::AI_Fight).getModified() < 70)
                continue;
            osg::Vec3f away = actor.getRefData().getPosition().asVec3() - feet;
            if (away.z() < -200.f || away.z() > top)
                continue;
            away.z() = 0.f;
            const float flat = away.length();
            if (flat > state.meleeReach)
                continue;
            if (flat > 150.f && (away / flat) * forward < cosHalf)
                continue;
            out.push_back(actor);
        }
        if (!out.empty())
            LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: blade sweep caught %d", static_cast<int>(out.size()));
        return true;
    }

    float CustomClient::getTopSpeed()
    {
        return state.mode == Mode::Driver ? state.topSpeed : 0.f;
    }

    float CustomClient::getSpeedMultiplier(bool boosting)
    {
        if (boosting)
            state.boostHeld = 0.f;
        return (state.topSpeed > 0.f ? 1.f : state.speed) * (boosting ? state.boost : 1.f) * (state.surgeTime > 0.f ? state.surgeSpeed : 1.f);
    }

    float CustomClient::getRemoteShotScale(const MWWorld::Ptr &shooter)
    {
        if (remoteShotScales.empty())
            return 0.f;
        mwmp::DedicatedPlayer *other = mwmp::PlayerList::getPlayer(shooter);
        if (!other)
            return 0.f;
        auto found = remoteShotScales.find(Misc::StringUtils::lowerCase(other->creatureRefId));
        return found == remoteShotScales.end() ? 0.f : found->second;
    }

    float CustomClient::getWeaponRate()
    {
        if (state.mode == Mode::None)
        {
            const Gun *gun = readiedGun();
            return gun ? gun->rate : 1.f;
        }
        return state.weaponRate;
    }

    bool CustomClient::getShotOverride(float &scale, float &speed)
    {
        if (state.mode == Mode::None)
        {
            const Gun *gun = readiedGun();
            if (!gun)
                return false;
            scale = gun->scale;
            speed = gun->speed;
            // recoil: the view jumps up and mostly settles back
            if (gun->recoil > 0.f)
                if (MWWorld::World *world = getWorldImp())
                {
                    MWWorld::Ptr player = MWMechanics::getPlayer();
                    const ESM::Position &at = player.getRefData().getPosition();
                    world->rotateObject(player, at.rot[0] - gun->recoil, at.rot[1], at.rot[2]);
                    gunRecover += gun->recoil * 0.8f;
                }
            return true;
        }
        scale = state.shotScale;
        speed = state.shotSpeed;
        return true;
    }

    void CustomClient::onProjectileStop(const std::string &ammoId, const osg::Vec3f &position, const std::string &what)
    {
        if (impactAmmo.empty() || !impactAmmo.count(Misc::StringUtils::lowerCase(ammoId)))
            return;
        std::ostringstream report;
        report << "/mmhit " << ammoId << " " << static_cast<int>(position.x()) << " " << static_cast<int>(position.y())
               << " " << static_cast<int>(position.z()) << " " << (what.empty() ? "terrain" : what);
        chatQueue.push_back(report.str());
    }

    bool CustomClient::findHitVolume(const osg::Vec3f &point, MWWorld::Ptr &target)
    {
        if (hitVolumes.empty())
            return false;
        for (const auto &guid : mwmp::PlayerList::getPlayerGuids())
        {
            mwmp::DedicatedPlayer *other = mwmp::PlayerList::getPlayer(guid);
            if (!other || other->creatureRefId.empty())
                continue;
            MWWorld::Ptr ptr = other->getPtr();
            if (ptr.isEmpty() || !ptr.isInCell())
                continue;
            std::string refId = Misc::StringUtils::lowerCase(other->creatureRefId);
            for (const auto &entry : hitVolumes)
            {
                if (refId.compare(0, entry.first.size(), entry.first) != 0)
                    continue;
                const ESM::Position &at = ptr.getRefData().getPosition();
                osg::Vec3f local = osg::Quat(at.rot[2], osg::Vec3f(0, 0, 1)) * (point - at.asVec3());
                if (std::abs(local.x()) <= entry.second.x() && std::abs(local.y()) <= entry.second.y()
                    && local.z() >= 0.f && local.z() <= entry.second.z() * 2.f)
                {
                    target = ptr;
                    return true;
                }
            }
        }
        return false;
    }

    bool CustomClient::findActivateVolume(MWWorld::Ptr &target)
    {
        MWRender::Camera *camera = getCamera();
        if (hitVolumes.empty() || !camera || state.mode != Mode::None)
            return false;
        osg::Vec3d focal, cameraPos;
        camera->getPosition(focal, cameraPos);
        osg::Quat look = osg::Quat(camera->getVehicleLookPitch(), osg::Vec3d(1, 0, 0)) * osg::Quat(camera->getVehicleLookYaw(), osg::Vec3d(0, 0, 1));
        osg::Vec3f point;
        return findHitVolumeAlong(osg::Vec3f(focal), look * osg::Vec3f(0, 1, 0), 900.f, target, point);
    }

    bool CustomClient::findHitVolumeAlong(const osg::Vec3f &origin, const osg::Vec3f &direction, float reach,
        MWWorld::Ptr &target, osg::Vec3f &point)
    {
        if (hitVolumes.empty())
            return false;
        for (float along = 0.f; along <= reach; along += 30.f)
        {
            point = origin + direction * along;
            if (findHitVolume(point, target))
                return true;
        }
        return false;
    }

    float CustomClient::getJumpHeight()
    {
        return state.mode == Mode::Driver ? state.jumpHeight : 0.f;
    }

    void CustomClient::onJump()
    {
        if (state.mode != Mode::Driver)
            return;
        LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: vehicle jump (%.0f)", state.jumpHeight);
        if (state.jumpGroup.empty() || !state.animation || !state.animation->hasAnimation(state.jumpGroup))
            return;
        if (state.oneShotGroup == state.jumpGroup)
            state.animation->disable(state.jumpGroup);
        playGroup(state.jumpGroup, false, 1.f);
    }

    float CustomClient::getJumpMultiplier()
    {
        return state.mode == Mode::Driver && state.surgeTime > 0.f ? state.surgeJump : 1.f;
    }

    bool CustomClient::steerLook(float yaw)
    {
        if (state.mode != Mode::Driver || state.handling != Handling::Car)
            return false;
        state.lookYaw += yaw;
        if (state.lookYaw > osg::PI) state.lookYaw -= 2.f * osg::PI;
        if (state.lookYaw < -osg::PI) state.lookYaw += 2.f * osg::PI;
        state.lookIdle = 0.f;
        if (MWRender::Camera *camera = getCamera())
            camera->setVehicleYawOffset(-state.lookYaw);
        return true;
    }

    void CustomClient::applyHandling(MWMechanics::Movement &movement, float dt)
    {
        // mm drunk: on foot, walking forward or back weaves from side to side (from "drunk" up, never when standing)
        if (state.mode == Mode::None && drunkNow > 0.2f && std::abs(movement.mPosition[1]) > 0.5f)
        {
            const float t = drunkClock;
            const float weave = (drunkNow - 0.2f) / 0.8f * 0.75f
                * (std::sin(t * 1.13f) * 0.65f + std::sin(t * 2.47f + 1.7f) * 0.35f);
            movement.mPosition[0] = osg::clampBetween(movement.mPosition[0] + weave, -1.f, 1.f);
        }
        if (state.mode != Mode::Driver || state.handling == Handling::Walk || dt <= 0.f)
            return;
        auto approach = [](float &value, float target, float step)
        {
            if (value < target) value = std::min(target, value + step);
            else value = std::max(target, value - step);
        };
        float forward = osg::clampBetween(movement.mPosition[1], -1.f, 1.f);
        float side = osg::clampBetween(movement.mPosition[0], -1.f, 1.f);
        float step = state.handlingAccel * dt;

        if (state.handling == Handling::Car)
        {
            // throttle builds and coasts down; pushing against the motion brakes twice as hard
            bool braking = forward * state.throttle < 0.f;
            approach(state.throttle, forward, forward == 0.f ? step * 0.6f : braking ? step * 2.f : step);
            approach(state.steer, side, dt * 5.f);
            // reverse gear is slower than forward
            if (state.throttle < -0.55f)
                state.throttle = -0.55f;
            // steering needs motion, and reverses when backing up
            float grip = std::min(1.f, std::abs(state.throttle) * 2.f) * (state.throttle < 0.f ? -1.f : 1.f);
            movement.mRotation[2] += state.steer * grip * state.handlingTurn * dt;
            movement.mPosition[0] = 0.f;
            movement.mPosition[1] = state.throttle;

            // the view drifts back behind the vehicle once it is moving and the mouse is left alone
            state.lookIdle += dt;
            if (state.lookIdle > 1.5f && std::abs(state.throttle) > 0.2f && state.lookYaw != 0.f)
            {
                state.lookYaw *= std::max(0.f, 1.f - dt * 1.8f);
                if (std::abs(state.lookYaw) < 0.002f)
                    state.lookYaw = 0.f;
                if (MWRender::Camera *camera = getCamera())
                    camera->setVehicleYawOffset(-state.lookYaw);
            }
        }
        else
        {
            // hover: every direction glides up to speed and drifts to a stop
            approach(state.throttle, forward, step);
            approach(state.slide, side, step);
            movement.mPosition[0] = state.slide;
            movement.mPosition[1] = state.throttle;
        }
    }

    bool CustomClient::filterAttackHeld(bool held)
    {
        // mm chaingun: the trigger never reaches the weapon (no swing, no reload); the gun fires by itself while held
        if (state.mode != Mode::None && state.gunRate > 0.f && state.armed)
        {
            state.gunHeld = held;
            return false;
        }
        if (state.mode == Mode::None || state.autoRate <= 0.f)
            return held;
        if (!held)
        {
            state.autoClock = 0.f;
            return false;
        }
        // Held = a press at the start of every period and a release half way through it
        float period = 1.f / state.autoRate;
        return std::fmod(state.autoClock, period) < period * 0.5f;
    }

    bool CustomClient::onKeyPressed(int scancode)
    {
        // End climbs out of a vehicle: one key nobody hits by accident, sent as the server's own chat command
        if (state.mode == Mode::None)
            return false;
        std::string command;
        auto bound = state.keys.find(scancode);
        if (bound != state.keys.end())
            command = bound->second;
        else if (scancode == SDL_SCANCODE_END)
            command = "/eject";
        else
            return false;
        LocalPlayer *localPlayer = Main::get().getLocalPlayer();
        Networking *networking = Main::get().getNetworking();
        if (!localPlayer || !networking)
            return false;
        localPlayer->chatMessage = command;
        networking->getPlayerPacket(ID_CHAT_MESSAGE)->setPlayer(localPlayer);
        networking->getPlayerPacket(ID_CHAT_MESSAGE)->Send();
        return true;
    }

    void CustomClient::onMeleeSwing(const std::string &attackType)
    {
        if (state.mode != Mode::Driver || !state.animation || !state.armed)
            return;
        // chop = attack1, slash = attack2, thrust = attack3; a model without that group cycles through what it has
        std::string swing = attackType == "slash" ? "attack2" : attackType == "thrust" ? "attack3" : "attack1";
        if (!state.animation->hasAnimation(swing))
        {
            static const char *groups[] = {"attack1", "attack2", "attack3"};
            swing.clear();
            for (int i = 0; i < 3 && swing.empty(); i++)
            {
                const char *candidate = groups[(state.nextSwing + i) % 3];
                if (state.animation->hasAnimation(candidate))
                    swing = candidate;
            }
            state.nextSwing++;
            if (swing.empty())
                return;
        }
        if (state.oneShotGroup == swing)
            state.animation->disable(swing);
        playGroup(swing, false, 1.f);
        state.animation->runAnimation(0.f);
        LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: melee %s plays %s", attackType.c_str(), swing.c_str());
    }

    bool CustomClient::getLaunchOverride(osg::Vec3f &position, osg::Quat &orientation)
    {
        if (state.mode == Mode::None)
            return false;

        MWWorld::World *world = getWorldImp();
        MWRender::Camera *camera = getCamera();
        MWWorld::Ptr player = MWMechanics::getPlayer();
        if (!world || !camera || player.isEmpty())
            return false;

        // Origin: the next launch point on the vehicle, turned with it
        osg::Vec3f base;
        float yaw = player.getRefData().getPosition().rot[2];
        if (state.mode == Mode::Gunner)
        {
            if (!findDrawn(state.driverName, base, yaw) && !findDriver(state.driverName, base, yaw))
                base = player.getRefData().getPosition().asVec3();
        }
        else
            base = player.getRefData().getPosition().asVec3();

        osg::Vec3f offset(0.f, 0.f, state.height);
        if (!state.launchOffsets.empty())
        {
            offset = state.launchOffsets[state.nextLaunch % state.launchOffsets.size()];
            state.nextLaunch++;
        }
        osg::Quat turn(yaw, osg::Vec3f(0, 0, -1));
        position = base + turn * offset;

        // The driver's own mech swings (the server can't see the shot in time to animate it)
        // Alternates with the launch points: first point = attack1 (right arm), second = attack2 (left arm). A shot
        // during a swing restarts it.
        if (state.mode == Mode::Driver && state.animation)
        {
            size_t shot = state.nextLaunch == 0 ? 0 : state.nextLaunch - 1;
            std::string swing = (shot % 2 == 1 && state.animation->hasAnimation("attack2")) ? "attack2" : "attack1";
            if (state.animation->hasAnimation(swing))
            {
                // play() swaps a different group in by itself; only the same group has to be stopped to restart it
                if (state.oneShotGroup == swing)
                    state.animation->disable(swing);
                playGroup(swing, false, 1.f);
                // Pose it now, so there is no frame between the old swing ending and the new one starting
                state.animation->runAnimation(0.f);
            }
        }

        // Target: whatever is under the crosshair, up to 20000 units out
        osg::Vec3d focal, cameraPos;
        camera->getPosition(focal, cameraPos);
        osg::Quat look = osg::Quat(camera->getVehicleLookPitch(), osg::Vec3d(1, 0, 0)) * osg::Quat(camera->getVehicleLookYaw(), osg::Vec3d(0, 0, 1));
        osg::Vec3f forward = look * osg::Vec3f(0, 1, 0);
        osg::Vec3f from = cameraPos;
        osg::Vec3f to = from + forward * 20000.f;
        MWPhysics::RayCastingResult hit = world->getRayCasting()->castRay(from, to, player);
        osg::Vec3f target = hit.mHit ? hit.mHitPos : to;

        osg::Vec3f direction = target - position;
        // Something right in front of the muzzle (or between the camera and the vehicle): fire straight along the
        // view rather than bending the shot into it at the rider's face
        if (direction * forward < 400.f)
            direction = forward;
        orientation.makeRotate(osg::Vec3f(0, 1, 0), direction);
        LOG_MESSAGE_SIMPLE(TimedLog::LOG_INFO, "Custom client: shot from %.0f %.0f %.0f toward %.0f %.0f %.0f (%s)",
            position.x(), position.y(), position.z(), target.x(), target.y(), target.z(), hit.mHit ? "hit" : "open sky");
        return true;
    }
}
