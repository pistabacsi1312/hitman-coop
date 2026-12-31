// Guns, gadgets and tools for both players (0.15.0 sync fix 26). Part of SdkWorld.cpp (it uses what is there),
// kept in a file of its own. The rules without the game: coop/Shots.h, coop/ItemPins.h, coop/ItemTriggers.h.
//
//  - A shot, ours or of a guard we run: told, and fired again in the other game by the same weapon in the hand
//    of the stand-in (or of that guard). See OnWeaponFired, TellShots, FirePeerShots.
//  - What it (or a bomb set off for the partner) hits here isn't hurt here: see HitForPartner.
//  - A guard's gun out of its holster or not: see WatchGuns.
//  - Items that hit the floor, break, go off, are switched on: see WatchItems, TellItemWords, ApplyItemWords.
//  - Guards who are sick, distracted or looking into something: see TakeErrands.

namespace {
template <size_t N>
bool CodeStarts(const void* p_Code, const uint8_t (&p_Bytes)[N]) {
    uint8_t s_Is[N] {};
    return p_Code && CopyGuarded(p_Code, s_Is, N) && std::memcmp(s_Is, p_Bytes, N) == 0;
}

int32_t OffsetAt(uintptr_t p_Code) {
    int32_t s_Offset = 0;
    return p_Code && CopyGuarded(reinterpret_cast<const void*>(p_Code), &s_Offset, sizeof(s_Offset)) && s_Offset > 0 && s_Offset < 0x4000 ? s_Offset : -1;
}

uintptr_t TheOnly(const char* p_Pattern) {
    const auto s_Found = CrashGuards::FindAll(p_Pattern);
    return s_Found.size() == 1 ? s_Found[0] : 0;
}

// Where the game's own code keeps what a shot needs. Read out of that code, so that another build of the game
// either has it at another place (found all the same) or isn't touched at all.
struct GunCode {
    bool known = false;      // enough to fire a weapon at a point
    int32_t firearm = -1;    // in a weapon: its IFirearm
    int32_t target = -1;     // in a weapon: the point it is aimed at
    int32_t ammo = -1;       // in a weapon: its bullets' settings (a null here is a crash)
    int32_t count = -1;      // in an actor: how many of its shots go where the weapon is aimed
    int32_t free = -1;       // in an actor: its shots go anywhere near
    int32_t point = -1;      // in an actor: the point its shots go to
    bool (*hasEvent)(void*, int32_t) = nullptr; // what an NPC is busy with

    GunCode() {
        if (const uintptr_t s_At = TheOnly("4C 8D A9 ?? ?? 00 00 48 8B F9 49 8B 45 00 49 8B CD 0F B6 F2"))
            firearm = OffsetAt(s_At + 3);

        if (const uintptr_t s_At = TheOnly("4C 8D 8F ?? ?? 00 00 4C 8D 45 ?? 48 8D 55 ?? E8")) {
            target = OffsetAt(s_At + 3);

            // The bullets' settings are read a little further on in the same code.
            for (uintptr_t i = s_At; i < s_At + 0x200 && ammo < 0; ++i) {
                static constexpr uint8_t c_Read[] = { 0x4C, 0x8B, 0xB7 };

                if (CodeStarts(reinterpret_cast<const void*>(i), c_Read))
                    ammo = OffsetAt(i + 3);
            }
        }

        if (const uintptr_t s_At = TheOnly("8B 90 ?? ?? 00 00 85 D2 74 ?? 48 8B 0D ?? ?? ?? ?? 80 B9 ?? ?? 00 00 00 74 ?? 8D 4A FF 89 88"))
            count = OffsetAt(s_At + 2);

        if (const uintptr_t s_At = TheOnly("80 B8 ?? ?? 00 00 00 75 ?? 0F 10 98 ?? ?? 00 00 0F 5C DE")) {
            free = OffsetAt(s_At + 2);
            point = OffsetAt(s_At + 12);
        }

        if (const uintptr_t s_At = TheOnly("44 8B 81 9C 01 00 00 48 8D 81 9C 00 00 00 45 33 C9 4E 8D 14 80 49 3B C2 74 16 66 0F 1F 44 00 00 39 10 74 0F "
                                           "48 83 C0 04 41 FF C1 49 3B C2 75 F0 32 C0 C3"))
            hasEvent = reinterpret_cast<bool (*)(void*, int32_t)>(s_At);

        known = firearm > 0 && target > 0 && ammo > 0 && count > 0 && free > 0 && point > 0;
        CoopLog::Fmt(known ? coop::LogLevel::Info : coop::LogLevel::Warn, "guns",
            "%s (weapon +%x, aimed at +%x, bullets +%x; actor: shots +%x, anywhere +%x, point +%x); what an NPC is busy with: %s",
            known ? "the game's own firing code is the one it was read from" : "the game's firing code isn't the one it was read from: shots aren't shared",
            firearm, target, ammo, count, free, point, hasEvent ? "known" : "not known");
    }
};

const GunCode& Guns() {
    static const GunCode s_Code;
    return s_Code;
}

void** TableOf(void* p_Object) {
    void** s_Table = nullptr;
    return p_Object && CopyGuarded(p_Object, &s_Table, sizeof(s_Table)) ? s_Table : nullptr;
}

void* CodeOf(void* p_Object, int p_Slot) {
    void* s_Code = nullptr;
    void** s_Table = TableOf(p_Object);
    return s_Table && CopyGuarded(&s_Table[p_Slot], &s_Code, sizeof(s_Code)) ? s_Code : nullptr;
}

void* FirearmOf(ZHM5ItemWeapon* p_Weapon) { return reinterpret_cast<uint8_t*>(p_Weapon) + Guns().firearm; }

// ---- The game's own functions, each on its own under SEH (raw values only, nothing that unwinds). ----

// 1: fired, 0: it had no bullet ready, -1: it faulted.
int FireRaw(ZHM5ItemWeapon* p_Weapon) noexcept {
    __try {
        return Hooks::ZHM5ItemWeapon_FireProjectiles->CallOriginal(p_Weapon, true) ? 1 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool CallFirearm(void* p_Code, void* p_Firearm, uint64_t p_A, uint64_t p_B, uint64_t p_C) noexcept {
    __try {
        reinterpret_cast<uint64_t (*)(void*, uint64_t, uint64_t, uint64_t)>(p_Code)(p_Firearm, p_A, p_B, p_C);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int HasEventRaw(bool (*p_Has)(void*, int32_t), void* p_Events, int32_t p_What) noexcept {
    __try {
        return p_Has(p_Events, p_What) ? 1 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// A weapon given to an actor as a thing to hold has no bullets of its own yet: the game does this for the
// weapons it gives its guards.
bool ReadyToFire(ZHM5ItemWeapon* p_Weapon) {
    static constexpr uint8_t c_Mode[] = { 0x0F, 0xB6, 0x41, 0x18, 0xC3 };
    static constexpr uint8_t c_Setup[] = { 0x48, 0x89, 0x5C, 0x24, 0x20, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x33, 0xED };
    void* s_Firearm = FirearmOf(p_Weapon);
    void* s_Setup = CodeOf(s_Firearm, 15);
    uint8_t s_Mode = 0;

    if (!CodeStarts(CodeOf(s_Firearm, 16), c_Mode) || !CopyGuarded(static_cast<uint8_t*>(s_Firearm) + 0x18, &s_Mode, 1))
        return true; // (as it comes)

    return s_Mode == 1 || (CodeStarts(s_Setup, c_Setup) && CallFirearm(s_Setup, s_Firearm, 1, 0, 0));
}

// Flash and bang, no bullet.
bool ShowShot(ZHM5ItemWeapon* p_Weapon) {
    static constexpr uint8_t c_Code[] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8D, 0x99 };
    void* s_Firearm = FirearmOf(p_Weapon);
    void* s_Code = CodeOf(s_Firearm, 48);
    return CodeStarts(s_Code, c_Code) && CallFirearm(s_Code, s_Firearm, 0, 1, 1);
}

// No further shot: an automatic weapon's sound goes on until it is told so.
void EndShots(ZHM5ItemWeapon* p_Weapon) {
    static constexpr uint8_t c_Code[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x01, 0x48, 0x8B, 0xD9, 0xFF, 0x90, 0x88, 0x01, 0x00, 0x00 };
    void* s_Firearm = FirearmOf(p_Weapon);

    if (void* s_Code = CodeOf(s_Firearm, 51); CodeStarts(s_Code, c_Code))
        CallFirearm(s_Code, s_Firearm, 0, 0, 0);
}

// Whether an NPC has its gun in hand.
bool GunOut(ZActor* p_Actor) {
    auto* s_Handler = p_Actor ? p_Actor->m_pInventoryHandler : nullptr;
    void** s_InHand = nullptr;
    void* s_What = nullptr;

    return s_Handler && s_Handler->m_rMainWeapon.m_entityRef.m_pObj && CopyGuarded(reinterpret_cast<const uint8_t*>(s_Handler) + 0x90, &s_InHand, sizeof(s_InHand)) &&
        s_InHand && CopyGuarded(s_InHand, &s_What, sizeof(s_What)) && s_What == s_Handler->m_rMainWeapon.m_entityRef.m_pObj;
}

// Out of its holster, or back into it, by the game's own hand.
bool MoveGun(ZActor* p_Actor, bool p_Out) {
    static constexpr uint8_t c_Draw[] = { 0x48, 0x89, 0x5C, 0x24, 0x18, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x01, 0x48, 0x8B, 0xD9, 0xFF, 0x90, 0x48, 0x01, 0x00, 0x00, 0x48, 0x8B, 0xBB };
    static constexpr uint8_t c_Away[] = { 0x48, 0x8B, 0x89, 0x48, 0x02, 0x00, 0x00, 0xE8 };
    void* s_Actor = static_cast<IActor*>(p_Actor);
    void* s_Code = CodeOf(s_Actor, p_Out ? 30 : 31);

    if (p_Out)
        return CodeStarts(s_Code, c_Draw) && CallFirearm(s_Code, s_Actor, 0, 0, 0);

    for (int i = 0; s_Code && i < 0x60; ++i)
        if (CodeStarts(static_cast<const uint8_t*>(s_Code) + i, c_Away))
            return CallFirearm(s_Code, s_Actor, 0, 0, 0);

    return false;
}

// A field of SHitInfo, by its name in the game's type list. -1: not there.
int32_t HitField(const char* p_Name, uint32_t p_Least) {
    STypeID* s_Id = (*Globals::TypeRegistry)->GetTypeID(ZString("SHitInfo"));
    const IType* s_Type = s_Id ? s_Id->GetTypeInfo() : nullptr;

    if (s_Type && s_Type->IsClass()) {
        const auto* s_Class = reinterpret_cast<const IClassType*>(s_Type);

        for (uint16_t i = 0; i < s_Class->m_nProperties; ++i) {
            const auto& s_Property = s_Class->m_pProperties[i];
            const IType* s_FieldType = s_Property.m_propertyInfo.m_Type ? s_Property.m_propertyInfo.m_Type->GetTypeInfo() : nullptr;

            if (s_Property.m_pszPropertyName && std::strcmp(s_Property.m_pszPropertyName, p_Name) == 0 && s_FieldType && s_FieldType->m_nTypeSize >= p_Least)
                return static_cast<int32_t>(s_Property.m_propertyInfo.m_nExtraData);
        }
    }

    return -1;
}

// What is in the way from p_From to p_To, by the game's own collision.
bool RayHits(const coop::Vec3& p_From, const coop::Vec3& p_To, coop::Vec3& p_At) {
    if (!Globals::CollisionManager || !*Globals::CollisionManager)
        return false;

    ZRayQueryInput s_Input {
        .m_vFrom = float4(p_From.x, p_From.y, p_From.z, 1.f),
        .m_vTo = float4(p_To.x, p_To.y, p_To.z, 1.f),
    };
    ZRayQueryOutput s_Output {};

    if (!(*Globals::CollisionManager)->RayCastClosestHit(s_Input, &s_Output) || !s_Output.m_bHasHit)
        return false;

    const coop::Vec3 s_Hit { s_Output.m_vPosition.x, s_Output.m_vPosition.y, s_Output.m_vPosition.z };

    if (!std::isfinite(s_Hit.x) || !std::isfinite(s_Hit.y) || !std::isfinite(s_Hit.z) || coop::Distance(s_Hit, p_From) > coop::Distance(p_From, p_To) + 1.f)
        return false;

    p_At = s_Hit;
    return true;
}

bool Sane(const coop::Vec3& p_At) {
    return std::isfinite(p_At.x) && std::isfinite(p_At.y) && std::isfinite(p_At.z) && std::fabs(p_At.x) < 100000.f && std::fabs(p_At.y) < 100000.f &&
        std::fabs(p_At.z) < 100000.f && std::fabs(p_At.x) + std::fabs(p_At.y) + std::fabs(p_At.z) > 0.001f;
}

// The parts of an item that matter (coop::IsItemPart), down to three deep, by the name both games have for them.
// How many parts it looked at.
int WalkItem(const ZEntityRef& p_Item, const std::function<void(uint64_t, const ZEntityRef&)>& p_Do) {
    int s_Seen = 0;
    bool s_Any = false;
    const std::function<void(const ZEntityRef&, ZEntityBlueprintFactoryBase*, uint64_t, int)> s_Walk =
        [&](const ZEntityRef& p_At, ZEntityBlueprintFactoryBase* p_Blueprint, uint64_t p_Key, int p_Depth) {
            const int64_t s_Count = p_Blueprint->GetSubEntitiesCount();

            for (int i = 0; s_Count <= 400 && i < s_Count && ++s_Seen < 2000; ++i) {
                ZEntityRef s_Sub;
                s_Sub.m_pObj = p_Blueprint->GetSubEntity(p_At.m_pObj, i);

                if (!s_Sub.m_pObj || !s_Sub.GetEntity() || !s_Sub.GetEntity()->GetType())
                    continue;

                const uint64_t s_Key = coop::PartKey(p_Key, p_Blueprint->GetSubEntityId(i));

                if (coop::IsItemPart(s_Key)) {
                    s_Any = true;
                    p_Do(s_Key, s_Sub);
                }

                if (ZEntityBlueprintFactoryBase* s_Inner = p_Blueprint->GetSubEntityBlueprint(i); s_Inner && p_Depth < 3)
                    s_Walk(s_Sub, s_Inner, s_Key, p_Depth + 1);
            }
        };

    // The item itself or, when the game hands us only a part of it, what that is a part of.
    ZEntityRef s_Root = p_Item;

    for (int s_Up = 0; s_Up < 5 && !s_Any && s_Root && s_Root.GetEntity() && s_Root.GetEntity()->GetType(); ++s_Up) {
        if (ZEntityBlueprintFactoryBase* s_Blueprint = s_Root.GetBlueprintFactory())
            s_Walk(s_Root, s_Blueprint, coop::c_ItemKey, 1);

        s_Root = s_Root.GetLogicalParent();
    }

    return s_Seen;
}
}

// ---- Shots -------------------------------------------------------------------------------------------------

// From the hook, on whatever thread the game fires on: what is needed is copied, the rest waits for the frame.
void SdkWorld::OnWeaponFired(ZHM5ItemWeapon* p_Weapon) {
    if (!m_InScene || !p_Weapon)
        return;

    // Fired by the game itself (ours for the partner don't come by here): whoever holds it is ours to run again,
    // and what it hits counts.
    if (m_PartnerFire) {
        ZEntityRef s_Self;
        p_Weapon->GetID(s_Self);
        std::lock_guard s_Lock(m_GunMutex);

        for (FiredFor& s_Fired : m_FiredFor)
            if (s_Fired.who != 0 && (s_Fired.weapon == s_Self.m_pObj || s_Fired.raw == p_Weapon))
                s_Fired.until = 0.0;
    }

    if (!m_ShareShots || !p_Weapon->m_pOwner || !Guns().known)
        return;

    FiredShot s_Shot;
    s_Shot.ours = p_Weapon->m_pOwner.QueryInterface<ZHitman5>() != nullptr;

    if (!s_Shot.ours) {
        s_Shot.actor = p_Weapon->m_pOwner.QueryInterface<ZActor>();

        if (!s_Shot.actor || s_Shot.actor == m_PartnerActor || !m_ShareNpcGuns)
            return;
    }

    // Where the bullet goes, as the game's own code works it out a moment from now.
    float s_At[3] {};
    const uint8_t* s_From = reinterpret_cast<const uint8_t*>(p_Weapon) + Guns().target;

    if (s_Shot.actor) {
        const auto* s_Actor = reinterpret_cast<const uint8_t*>(s_Shot.actor);
        int32_t s_Count = 0;
        uint8_t s_Free = 0;

        if (CopyGuarded(s_Actor + Guns().count, &s_Count, sizeof(s_Count)) && s_Count == 0 && CopyGuarded(s_Actor + Guns().free, &s_Free, 1) && s_Free == 0)
            s_From = s_Actor + Guns().point;
    }

    if (!CopyGuarded(s_From, s_At, sizeof(s_At)))
        return;

    s_Shot.at = { s_At[0], s_At[1], s_At[2] };
    s_Shot.aimed = Sane(s_Shot.at);
    ZEntityRef s_Ref;
    p_Weapon->GetID(s_Ref);

    if (const auto* s_Spatial = s_Ref ? s_Ref.QueryInterface<ZSpatialEntity>() : nullptr)
        s_Shot.from = ToTransform(const_cast<ZSpatialEntity*>(s_Spatial)->GetObjectToWorldMatrix()).pos;

    std::lock_guard s_Lock(m_GunMutex);

    if (m_FiredShots.size() < 64)
        m_FiredShots.push_back(s_Shot);
}

// A bullet's way from a weapon: what it hits, and whether that is a character (whose game decides what comes of it).
coop::Shot SdkWorld::WhereItGoes(const FiredShot& p_Shot, uint64_t p_Who) const {
    coop::Shot s_Out;
    s_Out.who = p_Who;
    const float s_Aim = coop::Distance(p_Shot.from, p_Shot.at);

    if (s_Aim < 0.05f) {
        s_Out.at = p_Shot.at;
        s_Out.bullet = false;
        return s_Out;
    }

    // From just past the hand that holds it (not into the shooter's own body), on past what was aimed at.
    const coop::Vec3 s_Way = (p_Shot.at - p_Shot.from) * (1.f / s_Aim);
    const coop::Vec3 s_From = p_Shot.from + s_Way * std::min(0.6f, s_Aim * 0.5f);
    const coop::Vec3 s_Far = p_Shot.from + s_Way * 250.f;
    s_Out.at = s_Far;

    if (coop::Vec3 s_Hit; RayHits(s_From, s_Far, s_Hit))
        s_Out.at = s_Hit;

    float s_Nearest = 1e9f;
    uint64_t s_Hit = 0;
    coop::Vec3 s_Feet;
    const auto s_InTheWay = [&](const coop::Vec3& p_Feet, uint64_t p_Id = 0) {
        if (const float s_Along = coop::ThroughBody(s_From, s_Out.at, p_Feet); s_Along >= 0.f && s_Along < s_Nearest) {
            s_Nearest = s_Along;
            s_Hit = p_Id;
            s_Feet = p_Feet;
        }
    };

    for (const auto& [s_Id, s_Npc] : m_NpcsById)
        if (coop::Transform s_Xf; s_Npc && s_Npc != p_Shot.actor && s_Npc != m_PartnerActor && s_Npc->m_bEnabled && ActorTransform(s_Npc, s_Xf))
            s_InTheWay(s_Xf.pos, s_Id);

    if (coop::Transform s_Local; !p_Shot.ours && GetLocalAvatar(s_Local))
        s_InTheWay(s_Local.pos);

    if (coop::Transform s_Theirs; m_PartnerActor && !m_PartnerHidden && ActorTransform(m_PartnerActor, s_Theirs))
        s_InTheWay(s_Theirs.pos);

    if (s_Nearest < 1e8f) {
        s_Out.at = s_From + s_Way * s_Nearest;
        s_Out.bullet = false;

        if (const coop::Vec3 s_Spot = s_Out.at - s_Feet; m_ShowWounds && s_Hit && coop::SaneSpot(s_Spot)) {
            s_Out.hit = s_Hit;
            s_Out.spot = s_Spot;
        }
    }

    return s_Out;
}

// Each frame: the shots fired here since, to the partner.
void SdkWorld::TellShots() {
    std::vector<FiredShot> s_Fired;
    {
        std::lock_guard s_Lock(m_GunMutex);
        s_Fired.swap(m_FiredShots);
    }

    if (!m_InScene)
        return;

    for (FiredShot& s_Shot : s_Fired) {
        uint64_t s_Who = 0;

        // Only the guards our game runs: the others' shots are fired here for the partner.
        if (!s_Shot.ours && ((s_Who = NpcIdOf(s_Shot.actor)) == 0 || m_SessionPuppets.contains(s_Who)))
            continue;

        if (!Sane(s_Shot.from))
            continue;

        // Our 47 shoots at the middle of the screen. Where its weapon says it points is better (a shot from the
        // hip, a scope), unless that can't be: not where the camera looks at all.
        SVector3 s_Origin, s_Dir;

        if (s_Shot.ours && m_ViewWidth > 1.f && SDK()->ScreenToWorld(SVector2(m_ViewWidth * 0.5f, m_ViewHeight * 0.5f), s_Origin, s_Dir)) {
            const coop::Vec3 s_Look { s_Dir.x, s_Dir.y, s_Dir.z };
            const coop::Vec3 s_To = s_Shot.at - s_Shot.from;
            const float s_Long = coop::Length(s_To);

            if (!s_Shot.aimed || s_Long < 0.3f || (s_To.x * s_Look.x + s_To.y * s_Look.y + s_To.z * s_Look.z) < s_Long * 0.82f) {
                const coop::Vec3 s_Eye { s_Origin.x, s_Origin.y, s_Origin.z };
                const coop::Vec3 s_Far = s_Eye + s_Look * 250.f;
                coop::Vec3 s_Hit = s_Far;
                RayHits(s_Eye + s_Look * (coop::Distance(s_Eye, s_Shot.from) + 0.6f), s_Far, s_Hit);
                s_Shot.at = s_Hit;
                s_Shot.aimed = true;
            }
        }

        if (!s_Shot.aimed)
            continue;

        const coop::Shot s_Goes = WhereItGoes(s_Shot, s_Who);
        m_ShotsOut.Add(s_Goes);
        ++(s_Shot.ours ? m_GunCount.told : m_GunCount.npcTold);
        BlackBox::Note("guns", "%s fired: %.1f m, %s", s_Shot.ours ? "our 47" : NpcName(s_Who).c_str(), coop::Distance(s_Shot.from, s_Goes.at),
            s_Goes.bullet ? "into the world" : "at someone");
    }

    if (std::string s_Text = m_ShotsOut.Due(m_Now); !s_Text.empty())
        Tell("Coop_Shot", std::move(s_Text));
}

void SdkWorld::ApplyPeerShots(const std::string& p_Text) {
    if (!m_InScene || !m_ShareShots || m_GunsFaulted || !Guns().known)
        return;

    for (const coop::Shot& s_Shot : coop::SplitShots(p_Text)) {
        if (m_ShotsIn.size() >= 64)
            m_ShotsIn.erase(m_ShotsIn.begin());

        m_ShotsIn.push_back({ s_Shot, m_Now });
    }
}

// The weapon that shot is fired with here, and who holds it; null: not (yet) in hand.
ZHM5ItemWeapon* SdkWorld::WeaponOf(uint64_t p_Who, ZActor*& p_Actor, ZEntityRef& p_Ref) {
    if (p_Who == 0) {
        p_Actor = m_PartnerActor;

        if (!p_Actor || m_PartnerHidden)
            return nullptr;

        for (const StandInSlot* s_Slot : { &m_HandSlot, &m_LeftSlot }) {
            if (!s_Slot->item || s_Slot->hidden || s_Slot->ticket)
                continue;

            if (auto* s_Weapon = s_Slot->item.m_entityRef.QueryInterface<ZHM5ItemWeapon>()) {
                p_Ref = s_Slot->item.m_entityRef;
                return s_Weapon;
            }
        }

        return nullptr;
    }

    p_Actor = m_SessionPuppets.contains(p_Who) ? FindNpc(p_Who) : nullptr;

    if (!p_Actor || p_Actor == m_PartnerActor || !p_Actor->m_pInventoryHandler || ActorDown(p_Actor)) {
        p_Actor = nullptr;
        return nullptr;
    }

    p_Ref = p_Actor->m_pInventoryHandler->m_rMainWeapon.m_entityRef;

    if (!p_Ref || !p_Ref.GetEntity() || !p_Ref.GetEntity()->GetType())
        return nullptr;

    if (!GunOut(p_Actor)) {
        MoveGun(p_Actor, true);

        if (!GunOut(p_Actor))
            return nullptr;
    }

    return p_Ref.QueryInterface<ZHM5ItemWeapon>();
}

// Each frame: the partner's shots, fired by the same weapon here.
void SdkWorld::FirePeerShots() {
    if (!m_InScene)
        return;

    std::unordered_map<uint64_t, int> s_Now; // no more than two of one weapon in a frame

    for (auto s_It = m_ShotsIn.begin(); s_It != m_ShotsIn.end();) {
        const coop::Shot& s_Shot = s_It->first;
        ZActor* s_Actor = nullptr;
        ZEntityRef s_Ref;
        ZHM5ItemWeapon* s_Weapon = m_GunsFaulted ? nullptr : WeaponOf(s_Shot.who, s_Actor, s_Ref);

        if (!s_Weapon) {
            if (m_Now - s_It->second > coop::ShotTuning::waitForGun || !s_Actor || m_GunsFaulted) {
                ++m_GunCount.noGun;
                s_It = m_ShotsIn.erase(s_It);
            }
            else
                ++s_It;

            continue;
        }

        if (++s_Now[s_Shot.who] > 2) {
            ++s_It;
            continue;
        }

        // It ended in an NPC there: at the same spot of the same NPC here.
        coop::Shot s_Fire = s_Shot;

        if (s_Fire.hit) {
            coop::Transform s_Where;

            if (ZActor* s_Victim = m_ShowWounds ? FindNpc(s_Fire.hit) : nullptr; s_Victim && s_Victim != s_Actor && s_Victim->m_bEnabled && ActorTransform(s_Victim, s_Where)) {
                s_Fire.at = s_Where.pos + s_Fire.spot;
                s_Fire.bullet = true;
                ++m_GunCount.wounds;
            }
        }

        FireFor(s_Actor, s_Weapon, s_Ref, s_Fire);
        s_It = m_ShotsIn.erase(s_It);
    }

    // The last shot of a burst: its sound ends (some go on until they are told).
    for (auto& s_Fired : m_FiredFor) {
        if (!s_Fired.sounding || m_Now - s_Fired.shotAt < coop::ShotTuning::soundEnds)
            continue;

        s_Fired.sounding = false;
        ZActor* s_Actor = nullptr;
        ZEntityRef s_Ref;

        if (ZHM5ItemWeapon* s_Weapon = WeaponOf(s_Fired.who, s_Actor, s_Ref); s_Weapon && s_Ref.m_pObj == s_Fired.weapon)
            EndShots(s_Weapon);
    }

    std::lock_guard s_Lock(m_GunMutex);
    std::erase_if(m_FiredFor, [&](const FiredFor& p_Fired) { return !p_Fired.sounding && m_Now > p_Fired.until; });
    std::erase_if(m_Blasts, [&](const coop::Blast& p_Blast) { return m_Now > p_Blast.until; });
    std::erase_if(m_PeerLines, [&](const PeerLine& p_Line) { return m_Now > p_Line.until; });
    m_PartnerFire = !m_FiredFor.empty() || !m_Blasts.empty();
}

void SdkWorld::FireFor(ZActor* p_Actor, ZHM5ItemWeapon* p_Weapon, const ZEntityRef& p_Ref, const coop::Shot& p_Shot) {
    const GunCode& s_Code = Guns();
    auto* s_Raw = reinterpret_cast<uint8_t*>(p_Weapon);
    void* s_Bullets = nullptr;
    coop::Vec3 s_From = p_Shot.at;

    if (const auto* s_Spatial = p_Ref.QueryInterface<ZSpatialEntity>())
        s_From = ToTransform(const_cast<ZSpatialEntity*>(s_Spatial)->GetObjectToWorldMatrix()).pos;

    // Whose hits these are, before the first of them.
    {
        std::lock_guard s_Lock(m_GunMutex);
        auto s_It = std::find_if(m_FiredFor.begin(), m_FiredFor.end(), [&](const FiredFor& p_Fired) { return p_Fired.weapon == p_Ref.m_pObj; });

        if (s_It == m_FiredFor.end())
            s_It = m_FiredFor.insert(m_FiredFor.end(), FiredFor {});

        s_It->who = p_Shot.who;
        s_It->weapon = p_Ref.m_pObj;
        s_It->raw = p_Weapon;
        s_It->shotAt = m_Now;
        s_It->until = m_Now + coop::ShotTuning::blamed;
        s_It->sounding = true;
        m_PartnerFire = true;

        if (p_Shot.bullet && m_PeerLines.size() < 64)
            m_PeerLines.push_back({ s_From, p_Shot.at, m_Now + 1.0 });
    }

    const BlackBox::Guarded s_Guard("firing the partner's shot");
    const bool s_CanFire = p_Shot.bullet && ReadyToFire(p_Weapon) && CopyGuarded(s_Raw + s_Code.ammo, &s_Bullets, sizeof(s_Bullets)) && s_Bullets;
    int s_Fired = 0;

    if (s_CanFire) {
        // Aimed at that point, for this one shot.
        auto* s_Actor = reinterpret_cast<uint8_t*>(p_Actor);
        const float s_At[4] = { p_Shot.at.x, p_Shot.at.y, p_Shot.at.z, 0.f };
        const int32_t s_NoCount = 0;
        const uint8_t s_NotFree = 0;
        int32_t s_WasCount = 0;
        uint8_t s_WasFree = 0;
        float s_WasPoint[4] {}, s_WasTarget[4] {};

        if (CopyGuarded(s_Actor + s_Code.count, &s_WasCount, sizeof(s_WasCount)) && CopyGuarded(s_Actor + s_Code.free, &s_WasFree, 1) &&
            CopyGuarded(s_Actor + s_Code.point, s_WasPoint, 12) && CopyGuarded(s_Raw + s_Code.target, s_WasTarget, 12) &&
            CopyGuarded(&s_NoCount, s_Actor + s_Code.count, sizeof(s_NoCount)) && CopyGuarded(&s_NotFree, s_Actor + s_Code.free, 1) &&
            CopyGuarded(s_At, s_Actor + s_Code.point, 12) && CopyGuarded(s_At, s_Raw + s_Code.target, 12)) {
            s_Fired = FireRaw(p_Weapon);
            CopyGuarded(&s_WasCount, s_Actor + s_Code.count, sizeof(s_WasCount));
            CopyGuarded(&s_WasFree, s_Actor + s_Code.free, 1);
            CopyGuarded(s_WasPoint, s_Actor + s_Code.point, 12);
            CopyGuarded(s_WasTarget, s_Raw + s_Code.target, 12);
        }
    }

    if (s_Fired == 0 && ShowShot(p_Weapon))
        ++m_GunCount.shown;
    else if (s_Fired > 0)
        ++m_GunCount.fired;

    if (s_Fired < 0) {
        m_GunsFaulted = true;
        CoopLog::Fmt(coop::LogLevel::Error, "guns", "the game faulted firing the partner's shot: none are fired here until the next mission");
    }
}

// ---- What the partner's shots and bombs hit here --------------------------------------------------------------

// From the hooks, on whatever thread the game deals with a hit: true, and it does nothing here. Whoever is hurt
// is hurt in the game the shot was fired in (or the bomb set off in), and that game says so.
bool SdkWorld::HitForPartner(const void* p_HitInfo) {
    if (!m_PartnerFire || !p_HitInfo || !m_InScene)
        return false;

    static const int32_t s_OwnerAt = HitField("m_rWeaponOwner", 8), s_WeaponAt = HitField("m_rWeapon", 8), s_PosAt = HitField("m_vHitPos", 12);
    const auto* s_Hit = static_cast<const uint8_t*>(p_HitInfo);
    ZEntityRef s_Owner, s_Weapon;
    float s_Pos[3] {};

    if (s_OwnerAt < 0 || s_WeaponAt < 0 || !CopyGuarded(s_Hit + s_OwnerAt, &s_Owner.m_pObj, 8) || !CopyGuarded(s_Hit + s_WeaponAt, &s_Weapon.m_pObj, 8))
        return false;

    std::lock_guard s_Lock(m_GunMutex);

    if (s_Weapon.m_pObj && std::any_of(m_FiredFor.begin(), m_FiredFor.end(), [&](const FiredFor& p_Fired) { return p_Fired.weapon == s_Weapon.m_pObj && m_Now < p_Fired.until; })) {
        ++m_GunCount.spared;
        return true;
    }

    if (m_PartnerActor && s_Owner.m_pObj &&
        (s_Owner.m_pObj == m_Partner.m_pObj || (m_PartnerActor->m_pInventoryHandler && s_Owner.m_pObj == m_PartnerActor->m_pInventoryHandler->m_rActor.m_entityRef.m_pObj))) {
        ++m_GunCount.spared;
        return true;
    }

    // By something that went off for the partner: not what our own 47 does, nor a bullet of anyone's.
    if (!m_Blasts.empty() && s_PosAt >= 0 && CopyGuarded(s_Hit + s_PosAt, s_Pos, sizeof(s_Pos)) && coop::InBlast(m_Blasts, { s_Pos[0], s_Pos[1], s_Pos[2] }, m_Now) &&
        !HitByOurPlayer(p_HitInfo) && !(s_Weapon && s_Weapon.GetEntity() && s_Weapon.GetEntity()->GetType() && s_Weapon.QueryInterface<ZHM5ItemWeapon>())) {
        ++m_GunCount.spared;
        return true;
    }

    return false;
}

bool SdkWorld::BulletForPartner(const void* p_HitInfo) {
    static const int32_t s_WeaponAt = HitField("m_rWeapon", 8);
    ZEntityRef s_Weapon;

    if (s_WeaponAt < 0 || !p_HitInfo || !CopyGuarded(static_cast<const uint8_t*>(p_HitInfo) + s_WeaponAt, &s_Weapon.m_pObj, 8) || !s_Weapon.m_pObj)
        return false;

    std::lock_guard s_Lock(m_GunMutex);
    return std::any_of(m_FiredFor.begin(), m_FiredFor.end(), [&](const FiredFor& p_Fired) { return p_Fired.weapon == s_Weapon.m_pObj; });
}

void SdkWorld::AddBlast(const coop::Vec3& p_At) {
    std::lock_guard s_Lock(m_GunMutex);

    if (m_Blasts.size() < 32)
        m_Blasts.push_back({ p_At, m_Now + coop::ShotTuning::blast });

    m_PartnerFire = true;
}

// ---- Guards' guns ---------------------------------------------------------------------------------------------

void SdkWorld::WatchGuns() {
    if (!m_InScene || !m_ShareNpcGuns || m_Now < m_NextGunLook)
        return;

    m_NextGunLook = m_Now + 0.25;
    std::string s_Text;

    for (const auto& [s_Id, s_Npc] : m_NpcsById) {
        if (!s_Npc || s_Npc == m_PartnerActor || !s_Npc->m_bEnabled)
            continue;

        // The partner's to run: his gun as it is there.
        if (m_SessionPuppets.contains(s_Id)) {
            if (const auto s_Ours = m_GunsSeen.find(s_Id); s_Ours != m_GunsSeen.end())
                s_Ours->second.known = false;

            const auto s_Theirs = m_PeerGuns.find(s_Id);

            if (s_Theirs == m_PeerGuns.end() || s_Theirs->second.tries >= 5 || m_Now < s_Theirs->second.next || ActorDown(s_Npc) ||
                !s_Npc->m_pInventoryHandler || !s_Npc->m_pInventoryHandler->m_rMainWeapon.m_entityRef)
                continue;

            if (GunOut(s_Npc) == s_Theirs->second.out) {
                s_Theirs->second.tries = 0;
                continue;
            }

            s_Theirs->second.next = m_Now + 1.0;
            ++s_Theirs->second.tries;
            MoveGun(s_Npc, s_Theirs->second.out);
            ++m_GunCount.moved;
            continue;
        }

        // (Not at once: the word of a guard who is just being handed over can be here before he is.)
        if (const auto s_Old = m_PeerGuns.find(s_Id); s_Old != m_PeerGuns.end() && m_Now - s_Old->second.heardAt > 5.0)
            m_PeerGuns.erase(s_Old);

        if (!s_Npc->m_pInventoryHandler || !s_Npc->m_pInventoryHandler->m_rMainWeapon.m_entityRef || ActorDown(s_Npc))
            continue;

        if (coop::WatchGun(m_GunsSeen[s_Id], GunOut(s_Npc)))
            s_Text += (s_Text.empty() ? "" : ";") + std::to_string(s_Id) + (m_GunsSeen[s_Id].out ? " 1" : " 0");

        if (s_Text.size() > 800) {
            Tell("Coop_NpcGuns", std::move(s_Text));
            s_Text.clear();
        }
    }

    if (!s_Text.empty())
        Tell("Coop_NpcGuns", std::move(s_Text));
}

// All of them again, for a partner who comes (back) in.
void SdkWorld::RetellGuns() {
    std::string s_Text;

    for (const auto& [s_Id, s_Gun] : m_GunsSeen) {
        if (!s_Gun.told || !s_Gun.known || m_SessionPuppets.contains(s_Id))
            continue;

        s_Text += (s_Text.empty() ? "" : ";") + std::to_string(s_Id) + (s_Gun.out ? " 1" : " 0");

        if (s_Text.size() > 800) {
            Tell("Coop_NpcGuns", std::move(s_Text));
            s_Text.clear();
        }
    }

    if (!s_Text.empty())
        Tell("Coop_NpcGuns", std::move(s_Text));
}

void SdkWorld::ApplyPeerGuns(const std::string& p_Text) {
    if (!m_InScene || !m_ShareNpcGuns)
        return;

    std::istringstream s_All(p_Text);
    std::string s_One;

    while (std::getline(s_All, s_One, ';')) {
        unsigned long long s_Id = 0;
        int s_Out = 0;

        if (std::sscanf(s_One.c_str(), "%llu %d", &s_Id, &s_Out) == 2 && s_Id && m_PeerGuns.size() < 4096)
            m_PeerGuns[s_Id] = { s_Out != 0, 0, 0.0, m_Now };
    }
}

// ---- Items: what they do ----------------------------------------------------------------------------------------

// Ten times a second: every item in the world known by the parts of it that speak (coop/ItemPins.h).
void SdkWorld::WatchItems(std::vector<coop::ItemChange>& p_Out) {
    if (!m_ShareGadgets || !m_ItemKeysReady || !m_InScene)
        return;

    if (!m_ItemListener) {
        m_ItemListener = true;
        ItemWatch::SetListener([this](const ItemWatch::Part& p_Part, uint32_t p_Pin) {
            std::lock_guard s_Lock(m_GunMutex);

            if (p_Part.part == coop::c_ItemKey && p_Pin == coop::c_IntoCasePin)
                m_InCase.insert(p_Part.item);
            else if (p_Part.part == coop::c_ItemKey && p_Pin == coop::c_OutOfCasePin)
                m_InCase.erase(p_Part.item);
            else if (m_ItemsHeard.size() < 256)
                m_ItemsHeard.push_back({ p_Part, p_Pin });
        });
    }

    const Owner47 s_Owner;
    coop::Transform s_Local;

    if (!GetLocalAvatar(s_Local))
        return;

    const bool s_First = m_WatchedItems.empty();
    const uint32_t s_Round = ++m_ItemRound;
    int s_Budget = 1500; // parts looked at in one go: a level's hundreds of items, a few at a time (4000 were a few ms)

    ForEachItem([&](uint64_t p_Id, ZHM5Item* p_Item, const ZEntityRef& p_Ref) {
        const auto [s_It, s_New] = m_WatchedItems.try_emplace(p_Ref.m_pObj);
        WatchedItem& s_Item = s_It->second;
        const bool s_Copy = m_CopyByItem.contains(p_Ref.m_pObj), s_Ours = s_Owner.Has(p_Item->m_pOwner);
        s_Item.id = p_Id;
        s_Item.round = s_Round;

        if (s_Ours)
            s_Item.oursAt = m_Now;

        if (s_New || s_Item.triggers)
            if (const auto* s_Spatial = p_Ref.QueryInterface<ZSpatialEntity>())
                s_Item.pos = ToTransform(const_cast<ZSpatialEntity*>(s_Spatial)->GetObjectToWorldMatrix()).pos;

        if (s_New) {
            s_Item.repo = ItemRepository(p_Item);

            // What a tool of our 47's left on the floor: an item the game made just now.
            if (!s_First && !s_Copy && coop::IsSpilled(s_Item.repo) && !m_SceneItemKeys.contains(p_Id) && coop::Distance(s_Item.pos, s_Local.pos) < coop::ItemPinTuning::spill) {
                const coop::Transform s_Xf = ToTransform(const_cast<ZSpatialEntity*>(p_Ref.QueryInterface<ZSpatialEntity>())->GetObjectToWorldMatrix());
                char s_Text[256];
                s_Item.spilled = Mix(Mix(p_Id, 0x5B111), static_cast<uint64_t>(m_Now * 1000.0)) | 1;
                std::snprintf(s_Text, sizeof(s_Text), "%llu %s %.4f %.4f %.4f %.5f %.5f %.5f %.5f", static_cast<unsigned long long>(s_Item.spilled),
                    s_Item.repo.c_str(), s_Xf.pos.x, s_Xf.pos.y, s_Xf.pos.z, s_Xf.rot.x, s_Xf.rot.y, s_Xf.rot.z, s_Xf.rot.w);
                Tell("Coop_ItemSpawn", s_Text);
                CoopLog::Fmt(coop::LogLevel::Info, "gadgets", "something spilled here (%s), told to the partner", s_Item.repo.c_str());
            }
        }

        if (s_Item.parts || (!s_Ours && !s_Copy && s_Budget <= 0))
            return;

        s_Item.parts = true;
        ZEntityRef s_Leaf;
        p_Item->GetID(s_Leaf);

        if (s_Leaf)
            ItemWatch::Add({ s_Leaf.m_pObj, p_Ref.m_pObj, coop::c_ItemKey });

        s_Budget -= 10 + WalkItem(p_Ref, [&](uint64_t p_Key, const ZEntityRef& p_Part) {
            if (coop::IsTriggerPart(p_Key)) {
                ItemWatch::Add({ p_Part.m_pObj, p_Ref.m_pObj, p_Key });
                ++s_Item.triggers;
                s_Item.blast |= std::any_of(std::begin(coop::c_ItemTriggers), std::end(coop::c_ItemTriggers),
                    [&](const coop::ItemTrigger& p_Row) { return p_Row.watch == p_Key && p_Row.blast; });
            }
        });

        m_GadgetsSeen += s_Item.triggers ? 1 : 0;
    });

    for (auto s_It = m_WatchedItems.begin(); s_It != m_WatchedItems.end();) {
        if (s_It->second.round == s_Round) {
            ++s_It;
            continue;
        }

        // Gone from the world. One that went off in this very moment is still told of (see TellItemWords).
        ItemWatch::Drop(s_It->first);
        {
            std::lock_guard s_Lock(m_GunMutex);
            m_InCase.erase(s_It->first);
        }
        m_ItemsGone[s_It->first] = { s_It->second, m_Now };

        if (s_It->second.spilled) {
            // Mopped up: there too.
            p_Out.push_back({ s_It->second.spilled, coop::ItemFlag_Taken, {} });
        }

        s_It = m_WatchedItems.erase(s_It);
    }

    std::erase_if(m_ItemsGone, [&](const auto& p_Gone) { return m_Now - p_Gone.second.second > 1.0; });

    if (!m_GadgetsLogged && s_Budget > 0) {
        m_GadgetsLogged = true;
        CoopLog::Fmt(coop::LogLevel::Info, "gadgets", "%zu items in this level listened to (%zu parts), %zu of them can go off or be switched on; %zu things to hack with the camera",
            m_WatchedItems.size(), ItemWatch::Count(), m_GadgetsSeen, m_Hacks.size());
    }
}

// Each frame: what items did here, to the partner.
void SdkWorld::TellItemWords() {
    std::vector<std::pair<ItemWatch::Part, uint32_t>> s_Heard;
    {
        std::lock_guard s_Lock(m_GunMutex);
        s_Heard.swap(m_ItemsHeard);
    }

    if (!m_InScene)
        return;

    for (const auto& [s_Part, s_Pin] : s_Heard) {
        // Something hacked with the camera.
        if (s_Part.part == coop::c_HackDone) {
            if (const auto s_Key = m_HackKeys.find(s_Part.object); s_Key != m_HackKeys.end() && m_ItemWords.Fresh({ s_Key->second, coop::c_HackDone, s_Pin }, m_Now)) {
                Tell("Coop_Hack", std::to_string(s_Key->second));
                CoopLog::Fmt(coop::LogLevel::Info, "gadgets", "hacked with the camera here, told to the partner");
            }

            continue;
        }

        const WatchedItem* s_Item = nullptr;

        if (const auto s_It = m_WatchedItems.find(s_Part.item); s_It != m_WatchedItems.end())
            s_Item = &s_It->second;
        else if (const auto s_Gone = m_ItemsGone.find(s_Part.item); s_Gone != m_ItemsGone.end())
            s_Item = &s_Gone->second.first;

        if (!s_Item)
            continue;

        const bool s_Core = s_Part.part == coop::c_ItemKey;

        // Our 47 hit someone with what it holds.
        if (s_Core && coop::IsBlowPin(s_Pin)) {
            if (m_Now - s_Item->oursAt < 0.5 && m_ItemWords.Fresh({ s_Item->id, coop::c_BlowKey, s_Pin }, m_Now)) {
                Tell("Coop_Blow", std::to_string(s_Pin));
                ++m_GunCount.blows;
            }

            continue;
        }

        // It hit the floor: if our 47 had it a moment ago (what the partner threw is theirs to tell).
        if (s_Core && m_Now - s_Item->oursAt > coop::ItemPinTuning::had)
            continue;

        const coop::ItemWord s_Word { s_Item->id, s_Part.part, s_Pin };

        if (!m_ItemWords.Fresh(s_Word, m_Now))
            continue;

        const coop::ItemTrigger* s_Row = s_Core ? nullptr : coop::FindItemTrigger(s_Part.part, s_Pin);

        // Set off here by the partner's own bullet: theirs, and what it does to anyone too.
        if (s_Row && s_Row->blast) {
            bool s_Theirs = false;
            {
                std::lock_guard s_Lock(m_GunMutex);
                s_Theirs = std::any_of(m_PeerLines.begin(), m_PeerLines.end(),
                    [&](const PeerLine& p_Line) { return coop::OffLine(p_Line.from, p_Line.to, s_Item->pos) < coop::ShotTuning::litByShot; });
            }

            if (s_Theirs)
                AddBlast(s_Item->pos);
        }

        Tell("Coop_ItemPin", coop::JoinItemWord(s_Word));
        ++m_GunCount.itemsTold;

        if (s_Row)
            CoopLog::Fmt(coop::LogLevel::Info, "gadgets", "%s went off (or was switched) here, told to the partner", s_Item->repo.c_str());
    }
}

void SdkWorld::ApplyPeerItemWord(const std::string& p_Text) {
    if (coop::ItemWord s_Word; m_InScene && m_ShareGadgets && coop::SplitItemWord(p_Text, s_Word) && m_ItemWordsIn.size() < 64)
        m_ItemWordsIn.emplace_back(s_Word, m_Now);
}

// Each frame: what the partner's items did, done by the same items here.
void SdkWorld::ApplyItemWords() {
    for (auto s_It = m_ItemWordsIn.begin(); s_It != m_ItemWordsIn.end();) {
        const coop::ItemWord s_Word = s_It->first;
        ZEntityRef s_Ref;
        ZHM5Item* s_Item = FindItem(s_Word.item, s_Ref);

        if (!s_Item) {
            // Not made here yet (thrown and gone off within a moment).
            if (m_Now - s_It->second < coop::ItemPinTuning::waitForIt) {
                ++s_It;
                continue;
            }

            CoopLog::Fmt(coop::LogLevel::Debug, "gadgets", "the partner's %llu did something, and it isn't here", static_cast<unsigned long long>(s_Word.item));
            s_It = m_ItemWordsIn.erase(s_It);
            continue;
        }

        s_It = m_ItemWordsIn.erase(s_It);

        if (!m_ItemWords.Fresh(s_Word, m_Now))
            continue;

        coop::Vec3 s_At {};

        if (const auto* s_Spatial = s_Ref.QueryInterface<ZSpatialEntity>())
            s_At = ToTransform(const_cast<ZSpatialEntity*>(s_Spatial)->GetObjectToWorldMatrix()).pos;

        const std::string s_Repo = ItemRepository(s_Item);

        if (const auto s_Copy = m_Copies.find(s_Word.item); s_Copy != m_Copies.end())
            s_Copy->second.wentOffAt = m_Now;

        if (s_Word.part == coop::c_ItemKey) {
            ZEntityRef s_Leaf;
            s_Item->GetID(s_Leaf);

            // (One that can blow up may do so at that.)
            if (const auto s_Known = m_WatchedItems.find(s_Ref.m_pObj); s_Known != m_WatchedItems.end() && s_Known->second.blast)
                AddBlast(s_At);

            if (s_Leaf) {
                const BlackBox::Guarded s_Guard("the partner's item hitting the floor");
                const ItemWatch::Quiet s_Quiet;
                s_Leaf.SignalOutputPin(s_Word.pin);
                ++m_GunCount.itemsDone;
            }

            continue;
        }

        const coop::ItemTrigger* s_Row = coop::FindItemTrigger(s_Word.part, s_Word.pin);
        ZEntityRef s_Act;

        if (s_Row)
            WalkItem(s_Ref, [&](uint64_t p_Key, const ZEntityRef& p_Part) {
                if (p_Key == s_Row->act)
                    s_Act = p_Part;
            });

        if (!s_Act) {
            CoopLog::Fmt(coop::LogLevel::Warn, "gadgets", "%s: went off for the partner, and what sets it off isn't in it here", s_Repo.c_str());
            continue;
        }

        if (s_Row->blast)
            AddBlast(s_At);

        CoopLog::Fmt(coop::LogLevel::Info, "gadgets", "%s: went off (or was switched) by the partner, done here too", s_Repo.c_str());
        const BlackBox::Guarded s_Guard("the partner's gadget going off");
        const ItemWatch::Quiet s_Quiet;
        s_Act.SignalInputPin(ZString(std::string_view(coop::c_TriggerPins[s_Row->actPin])));
        ++m_GunCount.itemsDone;
    }
}

// The partner's 47 hit someone with what it holds: the sound of it, from the stand-in's hand. Not a thing that
// breaks at that: it breaks in their hand, and goes from the stand-in's as they no longer hold it.
void SdkWorld::ApplyPeerBlow(const std::string& p_Text) {
    const uint32_t s_Pin = static_cast<uint32_t>(std::strtoul(p_Text.c_str(), nullptr, 10));

    if (!m_InScene || !m_ShareGadgets || !m_PartnerActor || m_PartnerHidden || !coop::IsBlowPin(s_Pin))
        return;

    if (!m_HandSlot.item || m_HandSlot.hidden || m_HandSlot.ticket || coop::IsFragile(m_HandSlot.made))
        return;

    if (auto* s_Item = m_HandSlot.item.m_entityRef.QueryInterface<ZHM5Item>()) {
        ZEntityRef s_Leaf;
        s_Item->GetID(s_Leaf);

        if (s_Leaf) {
            const BlackBox::Guarded s_Guard("the partner's blow");
            const ItemWatch::Quiet s_Quiet;
            s_Leaf.SignalOutputPin(s_Pin);
        }
    }
}

void SdkWorld::ApplyPeerHack(const std::string& p_Text) {
    const uint64_t s_Key = std::strtoull(p_Text.c_str(), nullptr, 10);
    const auto s_It = m_InScene ? m_Hacks.find(s_Key) : m_Hacks.end();

    if (s_It == m_Hacks.end() || !s_It->second.GetEntity() || !s_It->second.GetEntity()->GetType() ||
        !m_ItemWords.Fresh({ s_Key, coop::c_HackDone, coop::c_HackDonePin }, m_Now))
        return;

    CoopLog::Fmt(coop::LogLevel::Info, "gadgets", "hacked with the camera by the partner, done here too");
    const BlackBox::Guarded s_Guard("the partner's camera hack");
    const ItemWatch::Quiet s_Quiet;
    s_It->second.SignalInputPin(ZString("In"));
}

// ---- What guards are busy with -------------------------------------------------------------------------------------

// The NPCs our game runs that are sick, or were lured somewhere: ours until that is over, so they walk to one place.
std::vector<std::pair<uint64_t, bool>> SdkWorld::TakeErrands() {
    std::vector<std::pair<uint64_t, bool>> s_Out;

    if (!m_InScene || m_Now < m_NextErrandLook || !Guns().hasEvent)
        return s_Out;

    m_NextErrandLook = m_Now + 0.5;

    for (const auto& [s_Id, s_Npc] : m_NpcsById) {
        if (!s_Npc || s_Npc == m_PartnerActor || !s_Npc->m_bEnabled || !s_Npc->m_pKnowledge || m_SessionPuppets.contains(s_Id) || ActorDown(s_Npc))
            continue;

        uint8_t* s_Service = nullptr;
        void* s_Events = nullptr;
        int32_t s_Count = -1, s_Kinds[64] {};

        if (!CopyGuarded(reinterpret_cast<const uint8_t*>(s_Npc->m_pKnowledge) + 0x10, &s_Service, 8) || !s_Service || !CopyGuarded(s_Service + 0x10, &s_Events, 8) || !s_Events ||
            !CopyGuarded(static_cast<const uint8_t*>(s_Events) + 0x19C, &s_Count, sizeof(s_Count)) || s_Count <= 0 || s_Count > 64 ||
            !CopyGuarded(static_cast<const uint8_t*>(s_Events) + 0x9C, s_Kinds, sizeof(int32_t) * s_Count))
            continue;

        bool s_Sick = false, s_Away = false;

        for (int i = 0; i < s_Count && !s_Sick; ++i) {
            switch (static_cast<EAISharedEventType>(s_Kinds[i])) {
                case EAISharedEventType::AISET_Sick:
                case EAISharedEventType::AISET_SedativePoison:
                    s_Sick = HasEventRaw(Guns().hasEvent, s_Events, s_Kinds[i]) == 1; // (some in the list are over)
                    break;
                // Lured, or off to look at, fetch or see to something: a noise, a coin, a radio, a weapon on the
                // floor, someone lying there.
                case EAISharedEventType::AISET_Distracted:
                case EAISharedEventType::AISET_Order_CuriousBystander:
                case EAISharedEventType::AISET_Order_Investigate:
                case EAISharedEventType::AISET_Order_SearchPosition:
                case EAISharedEventType::AISET_Order_CheckLastPosition:
                case EAISharedEventType::AISET_Order_DeliverWeapon:
                case EAISharedEventType::AISET_Order_WaitForItemHandled:
                case EAISharedEventType::AISET_Order_GuardBody:
                case EAISharedEventType::AISET_Order_DragBody:
                case EAISharedEventType::AISET_Order_WakeUpUnconscious:
                case EAISharedEventType::AISET_Order_RecoverUnconscious:
                    s_Away = s_Away || HasEventRaw(Guns().hasEvent, s_Events, s_Kinds[i]) == 1;
                    break;
                default: break;
            }
        }

        if (s_Sick || s_Away)
            s_Out.emplace_back(s_Id, s_Sick);
    }

    return s_Out;
}

// ---- The rest --------------------------------------------------------------------------------------------------------

void SdkWorld::PrepareGear() { Guns(); }

void SdkWorld::ForgetMoments() {
    std::erase_if(m_OutgoingEvents, [](const auto& p_Event) {
        return p_Event.first == "Coop_Shot" || p_Event.first == "Coop_Blow" || p_Event.first == "Coop_ItemPin" || p_Event.first == "Coop_Fly";
    });
}

void SdkWorld::ClearGear() {
    ItemWatch::Clear();
    m_WatchedItems.clear();
    m_ItemsGone.clear();
    m_ItemWordsIn.clear();
    m_ItemWords.Clear();
    m_Hacks.clear();
    m_HackKeys.clear();
    m_GunsSeen.clear();
    m_PeerGuns.clear();
    m_ShotsIn.clear();
    m_ShotsOut = {};
    m_GunsFaulted = false;
    m_GadgetsLogged = false;
    m_GadgetsSeen = 0;
    m_NextGunLook = m_NextErrandLook = 0.0;
    std::lock_guard s_Lock(m_GunMutex);
    m_FiredShots.clear();
    m_FiredFor.clear();
    m_Blasts.clear();
    m_PeerLines.clear();
    m_ItemsHeard.clear();
    m_InCase.clear();
    m_PartnerFire = false;
}

std::string SdkWorld::DescribeGear() const {
    const GunCounts& c = m_GunCount;
    char s_Text[420];
    std::snprintf(s_Text, sizeof(s_Text),
        "shots: %u of ours and %u of guards told; theirs: %u fired here (%u at an NPC), %u only seen and heard, %u without a gun to fire; %u hits left to their game; "
        "guards' guns moved %u times; items: %u told, %u done here, %u blows%s",
        c.told, c.npcTold, c.fired, c.wounds, c.shown, c.noGun, c.spared.load(), c.moved, c.itemsTold, c.itemsDone, c.blows, m_GunsFaulted ? "; FAULTED, off" : "");
    return s_Text;
}
