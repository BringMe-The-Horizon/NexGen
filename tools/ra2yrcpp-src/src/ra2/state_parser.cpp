#include "ra2/state_parser.hpp"

#include "ra2yrproto/ra2yr.pb.h"

#include "constants.hpp"
#include "logging.hpp"
#include "protocol/helpers.hpp"
#include "ra2/abi.hpp"
#include "ra2/event_list.hpp"
#include "ra2/yrpp_export.hpp"
#include "utility/array_iterator.hpp"
#include "utility/serialize.hpp"

#include <fmt/core.h>
#include <ScenarioClass.h>
#include <WeaponTypeClass.h>
#include <WarheadTypeClass.h>

#undef GetMessage

#include <cstdint>
#include <google/protobuf/unknown_field_set.h>
#include <cstring>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

using namespace ra2;

ClassParser::ClassParser(Cookie c, ra2yrproto::ra2yr::Object* T) : c(c), T(T) {}

void Cell::copy_to(ra2yrproto::ra2yr::Cell* dst, const Cell* src) {
  dst->set_land_type(static_cast<ra2yrproto::ra2yr::LandType>(src->land_type));
  dst->set_radiation_level(src->radiation_level);
  dst->set_height(static_cast<i32>(src->height));
  dst->set_level(static_cast<i32>(src->level));
  dst->set_overlay_data(src->overlay_data);
  dst->set_tiberium_value(src->tiberium_value);
  dst->set_shrouded(src->shrouded);
  dst->set_passability(src->passability);
  dst->set_index(src->index);
  if (src->first_object != 0U) {
    dst->mutable_objects()->Clear();
    dst->add_objects()->set_pointer_self(src->first_object);
  }
  dst->set_wall_owner_index(src->wall_owner_index);
  dst->set_overlay_type_index(src->overlay_type_index);
}

namespace {
// Normal builds use the generated accessors. The compatible overload keeps
// the shipped protobuf ABI intact when relinking just the state parser
// against the previous schema. Both write exactly the same proto3 varints.
template <typename T>
auto magnetic_state(T* out, bool moving, u32 source, u32 target, int)
    -> decltype(out->set_magnetic_motion(moving), void()) {
  out->set_magnetic_motion(moving);
  out->set_locomotor_source(source);
  out->set_locomotor_target(target);
}
template <typename T>
void magnetic_state(T* out, bool moving, u32 source, u32 target, long) {
  auto* reflection = out->GetReflection();
  if (!moving && !source && !target &&
      reflection->GetUnknownFields(*out).empty()) return;
  auto* fields = reflection->MutableUnknownFields(out);
  for (int i = fields->field_count() - 1; i >= 0; --i) {
    const auto id = fields->field(i).number();
    if (id >= 66 && id <= 68) fields->DeleteSubrange(i, 1);
  }
  if (moving) fields->AddVarint(66, 1);
  if (source) fields->AddVarint(67, source);
  if (target) fields->AddVarint(68, target);
}
// The bundled client may use the previous generated schema. Preserve
// all other extension fields when a message is reused for a different unit.
template <typename T>
auto berserk_state(T* out, bool value, int)
    -> decltype(out->set_berserk(value), void()) {
  out->set_berserk(value);
}
template <typename T>
void berserk_state(T* out, bool value, long) {
  auto* reflection = out->GetReflection();
  if (!value && reflection->GetUnknownFields(*out).empty()) return;
  auto* fields = reflection->MutableUnknownFields(out);
  for (int i = fields->field_count() - 1; i >= 0; --i) {
    if (fields->field(i).number() == 69) fields->DeleteSubrange(i, 1);
  }
  if (value) fields->AddVarint(69, 1);
}
}  // namespace

void ClassParser::Object() {
  auto* P = reinterpret_cast<ObjectClass*>(c.src);
  T->set_unique_id(P->UniqueID);
  // Object messages are reused by array position. Clear unit-only fields here
  // so a removed miner cannot leave its telemetry on a replacement building.
  magnetic_state(T, false, 0, 0, 0);
  berserk_state(T, false, 0);
  T->set_is_harvester(false);
  T->set_garrison_telemetry_version(0);
  T->clear_garrison_occupants();
  T->set_garrison_range_leptons(0);
  T->set_garrison_damage_multiplier(0);
  T->set_garrison_rof_multiplier(0);
  T->set_garrison_can_fire(false);
  T->clear_garrison_fire_coordinates();
  T->set_recognition_telemetry_version(0);
  T->set_cloak_state(0);
  T->set_detected_houses(0);
  T->set_disguised(false);
  T->set_disguise_revealed(false);
  T->set_disguise_detected_houses(0);
  T->set_unloading(false);
  T->set_is_harvesting(false);
  T->set_cargo_capacity_units(0);
  T->set_stored_resource_units(0.0F);
  T->set_first_radio_link(0U);
  T->clear_destination();
  T->set_deployed(false);
  T->set_deploying(false);
  T->set_undeploying(false);
  T->set_parasite_eating_me(0U);
  T->set_movement_domain(ra2yrproto::ra2yr::UNIT_DOMAIN_UNKNOWN);
  T->set_health(P->Health);
  T->set_selected(P->IsSelected);
  T->set_in_limbo(P->InLimbo);
  T->set_on_map(P->IsOnMap);
  T->set_on_bridge(P->OnBridge);
  if (P->IsOnMap ||
      T->object_type() == ra2yrproto::ra2yr::ABSTRACT_TYPE_OVERLAY) {
    auto* q = T->mutable_coordinates();
    auto L = P->Location;
    q->set_x(L.X);
    q->set_y(L.Y);
    q->set_z(L.Z);
  }
}

void ClassParser::Mission() {
  Object();

  auto* P = reinterpret_cast<MissionClass*>(c.src);
  T->set_current_mission(
      static_cast<ra2yrproto::ra2yr::Mission>(P->CurrentMission));
}

void ClassParser::Radio() { Mission(); }

void ClassParser::Techno() {
  Radio();
  auto* P = reinterpret_cast<TechnoClass*>(c.src);
  T->set_pointer_house(reinterpret_cast<u32>(P->Owner));
  T->set_pointer_initial_owner(reinterpret_cast<u32>(P->InitialOwner));
  // 当前库存矿信用值 (矿车本趟带回多少钱 / 矿厂存了多少): 经 abi 包装调 StorageClass::GetTotalValue,
  // 不能直接 P->Tiberium.GetTotalValue() (JMP_THIS 在 MinGW 崩)。所有 techno 都有 Tiberium 成员, 非存储单位返0。
  T->set_stored_tiberium(ra2::abi::StorageClass_GetTotalValue::call(
      c.abi, reinterpret_cast<std::uintptr_t>(&P->Tiberium)));
  // v2: include the current house once in the two existing profile keys.
  // Techno multipliers already carry unit effects. Veterancy stays in Rust.
  // Garrison weapons use this building profile, so occupants stay unscaled.
  T->set_combat_telemetry_version(2);
  T->set_veterancy(P->Veterancy.Veterancy);
  const auto* owner = P->Owner;
  T->set_firepower_multiplier(P->FirepowerMultiplier * (owner ? owner->FirepowerMultiplier : 1.0));
  T->set_armor_multiplier(P->ArmorMultiplier * (owner ? owner->ArmorMultiplier : 1.0));
  T->set_current_weapon_number(P->CurrentWeaponNumber);
  // TechnoClass::InAir is a bookkeeping byte, not the native firing-domain
  // predicate. Jumpjets/missiles can leave it false throughout their flight.
  using IsInAir = bool (__thiscall*)(AbstractClass*);
  const auto inAir = reinterpret_cast<IsInAir>((*reinterpret_cast<void***>(P))[0x54 / 4]);
  T->set_airborne(inAir(P));
  T->set_maneuver_telemetry_version(2);
  T->set_crush_telemetry_version(1);
  T->set_crusher(false);
  T->set_crushable(false);
  T->set_transporter(reinterpret_cast<u32>(P->Transporter));
  T->set_target_object(reinterpret_cast<u32>(P->Target));
  T->set_turret_facing(P->SecondaryFacing.Current().Raw);
  T->set_body_facing(P->PrimaryFacing.Current().Raw);
  T->set_mind_controlled(P->MindControlledBy != nullptr);
  if (P->Berzerk || P->BerzerkDurationLeft) berserk_state(T, true, 0);
  T->set_immobilized(P->BeingWarpedOut || P->IsImmobilized);
  // Same pickup, travel and fall interval as the native mission guard.
  // A pointer is meaningful only if the reverse link matches in this frame.
  const bool moving = P->LocomotorSource || P->IsBeingManipulated ||
                      (P->IsFallingDown && P->BeingManipulatedBy);
  if (moving || P->LocomotorTarget)
    magnetic_state(T, moving, reinterpret_cast<u32>(P->LocomotorSource),
                   reinterpret_cast<u32>(P->LocomotorTarget), 0);
  T->set_recognition_telemetry_version(1);
  T->set_cloak_state(static_cast<unsigned>(P->CloakState));
  T->set_disguised(P->Disguised);
  T->set_disguise_revealed(P->InfantryBlinkTimer.GetTimeLeft()>0 || P->DisguiseBlinkTimer.GetTimeLeft()>0);
  uint32_t detected=0,disguiseDetected=0;
  if(P->IsOnMap && !P->InLimbo && MapClass::Instance) {
    const CellStruct coords{short(P->Location.X/256),short(P->Location.Y/256)};
    if(auto* cell=MapClass::Instance->TryGetCellAt(coords)) {
      if(cell->MapCoords==coords)for(int hi=0;hi<24;++hi) {
        if(cell->Sensors_InclHouse(hi))detected|=1u<<hi;
        if(cell->DisguiseSensors_InclHouse(hi))disguiseDetected|=1u<<hi;
      }
    }
  }
  T->set_detected_houses(detected);T->set_disguise_detected_houses(disguiseDetected);
  T->set_has_mind_control(false);
  T->set_has_locomotor_attack(false);
  using GetWeapon = WeaponStruct* (__thiscall*)(TechnoClass*, int);
  auto get = reinterpret_cast<GetWeapon>((*reinterpret_cast<void***>(P))[0x3F8 / 4]);
  for (int slot = 0; slot < 2; ++slot) {
    const auto* w = get(P, slot);
    const auto* wh = w && w->WeaponType ? w->WeaponType->Warhead : nullptr;
    if (wh) {
      if (wh->MindControl) T->set_has_mind_control(true);
      if (wh->IsLocomotor) T->set_has_locomotor_attack(true);
    }
  }
}

void ClassParser::Foot() {
  Techno();
  auto* P = reinterpret_cast<FootClass*>(c.src);
  T->set_speed_percentage(P->SpeedPercentage);
  T->set_speed_multiplier(P->SpeedMultiplier);
  // 正在吃我的恐怖机器人/乌贼 (非0=被寄生): 修车模式检测我方武装矿车被恐怖机器人上。
  T->set_parasite_eating_me(reinterpret_cast<u32>(P->ParasiteEatingMe));
  if (P->Destination != nullptr) {
    auto t = ra2::abi::AbstractClass_WhatAmI::call(c.abi, P->Destination);

    if (t == CellClass::AbsID) {
      auto* dest = reinterpret_cast<CellClass*>(P->Destination);
      auto coord = dest->Cell2Coord(dest->MapCoords);
      auto dd = T->mutable_destination();
      dd->set_x(coord.X);
      dd->set_y(coord.Y);
      dd->set_z(coord.Z);
    }
  }
}

void ClassParser::Aircraft() {
  Foot();
  auto* P = reinterpret_cast<AircraftClass*>(c.src);
  set_type_class(P->Type, ra2yrproto::ra2yr::ABSTRACT_TYPE_AIRCRAFT);
}

void ClassParser::Unit() {
  Foot();
  auto* P = reinterpret_cast<UnitClass*>(c.src);
  set_type_class(P->Type, ra2yrproto::ra2yr::ABSTRACT_TYPE_UNIT);
  T->set_deployed(P->Deployed);
  T->set_deploying(P->IsDeploying);
  T->set_is_harvester(P->Type->Harvester);
  T->set_crusher(P->Type->Crusher || P->Type->OmniCrusher);
  if (P->Type->Harvester) {
    T->set_unloading(P->Unloading);
    T->set_is_harvesting(P->IsHarvesting);
    T->set_cargo_capacity_units(P->Type->Storage);
    T->set_stored_resource_units(P->Tiberium.Tiberium1 + P->Tiberium.Tiberium2
                              + P->Tiberium.Tiberium3 + P->Tiberium.Tiberium4);
    if (P->RadioLinks.Items != nullptr && P->RadioLinks.Capacity > 0) {
      T->set_first_radio_link(reinterpret_cast<u32>(P->RadioLinks.Items[0]));
    }
  }
}

void ClassParser::Building() {
  Techno();
  auto* P = reinterpret_cast<BuildingClass*>(c.src);
  set_type_class(P->Type, ra2yrproto::ra2yr::ABSTRACT_TYPE_BUILDING);
  T->set_garrison_telemetry_version(1);
  if (!P->Type->CanBeOccupied) return;
  using GetCoords = CoordStruct* (__thiscall*)(AbstractClass*, CoordStruct*);
  CoordStruct origin{};
  reinterpret_cast<GetCoords>((*reinterpret_cast<void***>(P))[0x48 / 4])(P, &origin);
  auto* position = T->mutable_garrison_fire_coordinates();
  position->set_x(origin.X);position->set_y(origin.Y);position->set_z(origin.Z);
  const auto* rules = RulesClass::Instance.operator->();
  using RangeBonus = int (__thiscall*)(TechnoClass*);
  const auto bonus = reinterpret_cast<RangeBonus>((*reinterpret_cast<void***>(P))[0x404 / 4]);
  T->set_garrison_range_leptons((rules->OccupyWeaponRange + bonus(P)) * 256);
  T->set_garrison_damage_multiplier(rules->OccupyDamageMultiplier);
  T->set_garrison_rof_multiplier(rules->OccupyROFMultiplier);
  T->set_garrison_can_fire(P->Type->CanOccupyFire && !P->IsImmobilized && !P->BeingWarpedOut);
  for (int i = 0; i < P->Occupants.Count; ++i) {
    const auto* occupant = P->Occupants[i];
    if (!occupant || occupant->Health <= 0) continue;
    auto* value = T->add_garrison_occupants();
    value->set_reg_id(occupant->Type->ID);
    value->set_veterancy(occupant->Veterancy.Veterancy);
    value->set_firepower_multiplier(occupant->FirepowerMultiplier);
    const auto* weapon = (occupant->Veterancy.IsElite() ? occupant->Type->EliteOccupyWeapon :
                         occupant->Type->OccupyWeapon).WeaponType;
    if (weapon) value->set_weapon_id(weapon->ID);
  }

}

void ClassParser::Infantry() {
  Foot();
  auto* P = reinterpret_cast<InfantryClass*>(c.src);
  if (P->PermanentBerzerk && !P->Berzerk && !P->BerzerkDurationLeft)
    berserk_state(T, true, 0);
  set_type_class(P->Type, ra2yrproto::ra2yr::ABSTRACT_TYPE_INFANTRY);
  using Protected = bool (__thiscall*)(TechnoClass*);
  const auto protectedNow = reinterpret_cast<Protected>((*reinterpret_cast<void***>(P))[0x160 / 4]);
  T->set_crushable(P->Type->Crushable && !P->Uncrushable && !protectedNow(P) && !T->airborne());
  T->set_deployed(P->SequenceAnim == Sequence::Deployed ||
      P->SequenceAnim == Sequence::DeployedFire || P->SequenceAnim == Sequence::DeployedIdle);
  T->set_deploying(P->SequenceAnim == Sequence::Deploy);
  T->set_undeploying(P->SequenceAnim == Sequence::Undeploy);
}

void ClassParser::parse() {
  T->set_pointer_self(reinterpret_cast<u32>(c.src));
  auto t = ra2::abi::AbstractClass_WhatAmI::call(
      c.abi, reinterpret_cast<AbstractClass*>(c.src));

  if (t == UnitClass::AbsID) {
    Unit();
  } else if (t == BuildingClass::AbsID) {
    Building();
  } else if (t == InfantryClass::AbsID) {
    Infantry();
  } else if (t == AircraftClass::AbsID) {
    Aircraft();
  } else {
    // eprintf("unknown ObjectClass: {}", static_cast<int>(t));
  }
}

void ClassParser::set_type_class(void* ttc, ra2yrproto::ra2yr::AbstractType t) {
  T->set_object_type(t);
  T->set_pointer_technotypeclass(reinterpret_cast<u32>(ttc));
  auto* liveType = reinterpret_cast<TechnoTypeClass*>(ttc);
  T->set_opportunity_fire(liveType->OpportunityFire);
  T->set_immune_psionics(liveType->ImmuneToPsionics);
  T->set_immune_radiation(liveType->ImmuneToRadiation);
  // Read the live type (including map overrides), not a static rules.ini copy.
  // Buildings and off-map/transported units do not belong to troop groups.
  if (t == ra2yrproto::ra2yr::ABSTRACT_TYPE_BUILDING ||
      !T->on_map() || T->in_limbo() || T->health() <= 0) {
    return;
  }
  auto* type = reinterpret_cast<TechnoTypeClass*>(ttc);
  if (t == ra2yrproto::ra2yr::ABSTRACT_TYPE_AIRCRAFT || type->JumpJet ||
      type->BalloonHover || type->ConsideredAircraft ||
      type->MovementZone == MovementZone::Fly || type->SpeedType == SpeedType::Winged) {
    T->set_movement_domain(ra2yrproto::ra2yr::UNIT_DOMAIN_AIR);
    return;
  }
  const bool amphibious = type->MovementZone == MovementZone::Amphibious ||
      type->MovementZone == MovementZone::AmphibiousCrusher ||
      type->MovementZone == MovementZone::AmphibiousDestroyer ||
      type->SpeedType == SpeedType::Amphibious || type->SpeedType == SpeedType::Hover;
  if (amphibious) {
    auto* object = reinterpret_cast<ObjectClass*>(c.src);
    MapClass* map = MapClass::Instance;
    auto* cell = map ? map->TryGetCellAt(object->Location) : nullptr;
    if (object->OnBridge) {
      T->set_movement_domain(ra2yrproto::ra2yr::UNIT_DOMAIN_LAND);
    } else if (cell) {
      T->set_movement_domain(cell->LandType == LandType::Water
          ? ra2yrproto::ra2yr::UNIT_DOMAIN_SEA : ra2yrproto::ra2yr::UNIT_DOMAIN_LAND);
    }
    return;
  }
  const bool naval = type->Naval || type->MovementZone == MovementZone::Water ||
      type->MovementZone == MovementZone::WaterBeach ||
      type->SpeedType == SpeedType::Float || type->SpeedType == SpeedType::FloatBeach;
  T->set_movement_domain(naval ? ra2yrproto::ra2yr::UNIT_DOMAIN_SEA
                             : ra2yrproto::ra2yr::UNIT_DOMAIN_LAND);
}

TypeClassParser::TypeClassParser(Cookie c,
                                 ra2yrproto::ra2yr::ObjectTypeClass* T)
    : c(c), T(T) {}

void TypeClassParser::AbstractType() {
  auto* P = reinterpret_cast<AbstractTypeClass*>(c.src);
  T->set_name(P->Name);
  T->set_reg_id(P->ID);
}

void TypeClassParser::AircraftType() {
  TechnoType();
  auto* P = reinterpret_cast<AircraftTypeClass*>(c.src);

  T->set_array_index(P->ArrayIndex);
  T->set_type(ra2yrproto::ra2yr::ABSTRACT_TYPE_AIRCRAFTTYPE);
}

void TypeClassParser::TechnoType() {
  ObjectType();
  auto* P = reinterpret_cast<TechnoTypeClass*>(c.src);
  T->set_cost(P->Cost);
  T->set_soylent(P->Soylent);
  auto A = abi::DVCIterator(&P->Prerequisite);
  T->mutable_prerequisites()->Clear();
  for (auto r : A) {
    T->add_prerequisites(static_cast<int>(r));
  }
  T->set_required_houses(P->RequiredHouses);
  T->set_forbidden_houses(P->ForbiddenHouses);
  T->set_owner_flags(P->OwnerFlags);
  T->set_tech_level(P->TechLevel);
  T->set_build_limit(P->BuildLimit);
  T->set_naval(P->Naval);
  T->set_requires_stolen_allied_tech(P->RequiresStolenAlliedTech);
  T->set_requires_stolen_soviet_tech(P->RequiresStolenSovietTech);
  T->set_requires_stolen_third_tech(P->RequiresStolenThirdTech);
  T->set_strength(P->Strength);
}

void TypeClassParser::UnitType() {
  TechnoType();
  auto* P = reinterpret_cast<UnitTypeClass*>(c.src);

  T->set_array_index(P->ArrayIndex);
  T->set_type(ra2yrproto::ra2yr::ABSTRACT_TYPE_UNITTYPE);
}

void TypeClassParser::InfantryType() {
  TechnoType();
  auto* P = reinterpret_cast<InfantryTypeClass*>(c.src);

  T->set_array_index(P->ArrayIndex);
  T->set_type(ra2yrproto::ra2yr::ABSTRACT_TYPE_INFANTRYTYPE);
}

void TypeClassParser::ObjectType() {
  AbstractType();
  auto* P = reinterpret_cast<ObjectTypeClass*>(c.src);
  T->set_armor_type(static_cast<ra2yrproto::ra2yr::Armor>(P->Armor));
}

void TypeClassParser::BuildingType() {
  TechnoType();
  auto* P = reinterpret_cast<BuildingTypeClass*>(c.src);
  T->set_array_index(P->ArrayIndex);
  T->set_power_drain(P->PowerDrain);
  T->set_power_bonus(P->PowerBonus);
  T->set_type(ra2yrproto::ra2yr::ABSTRACT_TYPE_BUILDINGTYPE);
  T->set_is_base_defense(P->IsBaseDefense);
  T->set_wall(P->Wall);
  T->set_build_category(
      static_cast<ra2yrproto::ra2yr::BuildCategory>(P->BuildCat));
}

void TypeClassParser::OverlayType() {
  ObjectType();
  auto* P = reinterpret_cast<OverlayTypeClass*>(c.src);
  T->set_array_index(P->ArrayIndex);
  T->set_wall(P->Wall);
  T->set_strength(P->Strength);
  T->set_type(ra2yrproto::ra2yr::ABSTRACT_TYPE_OVERLAYTYPE);
}

// Members of AbstractTypeClass::Array which have no production heap metadata.
// Keep their pointer slots addressable without adding names to legacy build searches.
static bool is_catalog_reference(::AbstractType type) {
  switch (type) {
    case ::AbstractType::AITriggerType:
    case ::AbstractType::AnimType:
    case ::AbstractType::BulletType:
    case ::AbstractType::Campaign:
    case ::AbstractType::HouseType:
    case ::AbstractType::IsotileType:
    case ::AbstractType::ParticleSystemType:
    case ::AbstractType::ParticleType:
    case ::AbstractType::ScriptType:
    case ::AbstractType::Side:
    case ::AbstractType::SmudgeType:
    case ::AbstractType::SuperWeaponType:
    case ::AbstractType::TagType:
    case ::AbstractType::TaskForce:
    case ::AbstractType::TeamType:
    case ::AbstractType::TerrainType:
    case ::AbstractType::Tiberium:
    case ::AbstractType::TriggerType:
    case ::AbstractType::VoxelAnimType:
    case ::AbstractType::WarheadType:
    case ::AbstractType::WeaponType:
      return true;
    default:
      return false;
  }
}

void TypeClassParser::parse() {
  T->Clear();
  T->set_pointer_self(reinterpret_cast<u32>(c.src));
  auto t = ra2::abi::AbstractClass_WhatAmI::call(
      c.abi, reinterpret_cast<AbstractClass*>(c.src));

  if (t == BuildingTypeClass::AbsID) {
    BuildingType();
  } else if (t == AircraftTypeClass::AbsID) {
    AircraftType();
  } else if (t == InfantryTypeClass::AbsID) {
    InfantryType();
  } else if (t == UnitTypeClass::AbsID) {
    UnitType();
  } else if (t == OverlayTypeClass::AbsID) {
    OverlayType();
  } else if (is_catalog_reference(t)) {
    T->set_type(static_cast<ra2yrproto::ra2yr::AbstractType>(t));
    T->set_array_index(-1);
  } else {
    eprintf("unknown TypeClass: {}", static_cast<int>(t));
  }
}

EventParser::EventParser(const EventClass* src, ra2yrproto::ra2yr::Event* T,
                         u32 time)
    : src(src), T(T), time(time) {}

static void parse_TargetClass(const TargetClass& s,
                              ra2yrproto::ra2yr::TargetClass* d) {
  d->set_m_id(s.m_ID);
  d->set_m_rtti(s.m_RTTI);
}

template <typename EventT, typename MessageT>
static auto parse_MegaMission_common(const EventT& e, MessageT* m) {
  parse_TargetClass(e.Whom, m->mutable_whom());
  m->set_mission(static_cast<ra2yrproto::ra2yr::Mission>(e.Mission));
  parse_TargetClass(e.Target, m->mutable_target());
  parse_TargetClass(e.Destination, m->mutable_destination());
  return std::make_tuple(e, m);
}

void EventParser::MegaMission() {
  if (src->Type == EventType::MEGAMISSION) {
    auto [x, m] = parse_MegaMission_common(src->Data.MegaMission,
                                           T->mutable_mega_mission());
    parse_TargetClass(x.Follow, m->mutable_follow());
    m->set_is_planning_event(x.IsPlanningEvent);
  } else if (src->Type == EventType::MEGAMISSION_F) {
    auto [x, m] = parse_MegaMission_common(src->Data.MegaMission_F,
                                           T->mutable_mega_mission_f());
    m->set_speed(x.Speed);
    m->set_max_speed(x.MaxSpeed);
  } else {
    throw std::runtime_error(fmt::format(
        "invalid event type: {}", static_cast<unsigned char>(src->Type)));
  }
}

void EventParser::Deploy() {
  auto* d = T->mutable_deploy();
  parse_TargetClass(src->Data.Deploy.Whom, d->mutable_whom());
}

void EventParser::Sell() {
  const auto& x = src->Data.Sell;
  auto* d = T->mutable_sell();
  parse_TargetClass(x.Whom, d->mutable_whom());
}

void EventParser::Production() {
  const auto& x = src->Data.Production;
  auto* d = T->mutable_production();
  d->set_rtti_id(x.RTTI_ID);
  d->set_heap_id(x.Heap_ID);
  d->set_is_naval(x.IsNaval);
}

void EventParser::Place() {
  const auto& x = src->Data.Place;
  auto* d = T->mutable_place();
  d->set_rtti_type(static_cast<ra2yrproto::ra2yr::AbstractType>(x.RTTIType));
  d->set_heap_id(x.HeapID);
  d->set_is_naval(x.IsNaval);
  auto& ll = x.Location;
  auto* loc = d->mutable_location();
  loc->set_x(ll.X);
  loc->set_y(ll.Y);
}

void EventParser::parse() {
  T->set_event_type(static_cast<ra2yrproto::ra2yr::NetworkEvent>(src->Type));
  T->set_is_executed(src->IsExecuted);
  T->set_house_index(src->HouseIndex);
  T->set_frame(src->Frame);
  T->set_timing(time);
  switch (src->Type) {
    case EventType::DEPLOY:
      Deploy();
      break;
    case EventType::PRODUCE:
      Production();
      break;
    case EventType::PLACE:
      Place();
      break;
    case EventType::SELL:
      Sell();
      break;
    case EventType::MEGAMISSION:
      MegaMission();
      break;
    case EventType::MEGAMISSION_F:
      MegaMission();
      break;
    default:
      break;
  }
}

static void parse_Cell(Cell* C, int ix, const CellClass& cc) {
  C->radiation_level = cc.RadLevel;
  C->land_type = static_cast<i32>(cc.LandType);
  C->height = cc.Height;
  C->level = cc.Level;
  C->overlay_data = cc.OverlayData;
  C->tiberium_value = 0;
  int ff = static_cast<int>(cc.AltFlags);
  C->shrouded = ((ff & 0x8) == 0);
  C->passability = cc.Passability;
  C->index = ix;
  if (C->land_type ==
      static_cast<int>(ra2yrproto::ra2yr::LandType::LAND_TYPE_Tiberium)) {
    C->tiberium_value = ra2::abi::get_tiberium_value(cc);
  }
  C->first_object = reinterpret_cast<std::uintptr_t>(cc.FirstObject);
  C->wall_owner_index = cc.WallOwnerIndex;
  C->overlay_type_index = cc.OverlayTypeIndex;
}

std::vector<CellClass*> ra2::get_valid_cells(MapClass* M) {
  std::vector<CellClass*> res;
  auto L = M->MapCoordBounds;
  // Initialize valid cells
  for (int j = 0; j <= L.Bottom; j++) {
    for (int i = 0; i <= L.Right; i++) {
      CellStruct coords{static_cast<i16>(i), static_cast<i16>(j)};
      auto* cc = M->TryGetCellAt(coords);
      if (cc != nullptr) {
        res.push_back(cc);
      }
    }
  }
  return res;
}

static void parse_cells(Cell* dest, CellClass** src, std::size_t c,
                        const LTRBStruct& L, std::size_t remaining) {
  for (std::size_t k = 0; k < c; k++) {
    // Read every field on every scheduled frame. Prefetch only hides the
    // latency of the same future CellClass reads; bounds include the next chunk.
#if defined(__GNUC__) || defined(__clang__)
    if (k + 32 < remaining) {
      const auto* future = src[k + 32];
      __builtin_prefetch(&future->MapCoords, 0, 3);
      __builtin_prefetch(&future->OverlayTypeIndex, 0, 3);
      __builtin_prefetch(&future->FirstObject, 0, 3);
      __builtin_prefetch(&future->Height, 0, 3);
    }
#endif
    auto* cc = src[k];
    const int ix = (L.Right + 1) * (cc->MapCoords.Y) + (cc->MapCoords.X);

    auto& C = dest[k];
    parse_Cell(&C, ix, *cc);
  }
}

static void update_modified_cells(
    const Cell* current, Cell* previous, std::size_t c,
    gpb::RepeatedPtrField<ra2yrproto::ra2yr::Cell>* difference) {
  for (std::size_t k = 0; k < c; k++) {
    auto& C = current[k];
    if (!serialize::bytes_equal(&C, &previous[k])) {
      C.copy_to(difference->Add(), &C);
      previous[k] = C;
    }
  }
}

template <int N>
static void apply_cell_stride(
    Cell* previous, Cell* cell_buf, CellClass** cells,
    gpb::RepeatedPtrField<ra2yrproto::ra2yr::Cell>* difference, MapClass* M, std::size_t remaining) {
  const auto& L = M->MapCoordBounds;
  parse_cells(cell_buf, cells, N, L, remaining);
  if (!serialize::bytes_equal(cell_buf, previous, sizeof(Cell) * N)) {
    update_modified_cells(cell_buf, previous, N, difference);
  }
}

// TODO(shmocz): objects
void ra2::parse_map(
    std::vector<Cell>* previous, MapClass* D,
    gpb::RepeatedPtrField<ra2yrproto::ra2yr::Cell>* difference) {
  static constexpr int chunk = 128;
  static std::vector<CellClass*> valid_cell_objects;
  static std::array<Cell, chunk> cell_buf;

  // Initialize valid cells
  if (valid_cell_objects.empty()) {
    valid_cell_objects = get_valid_cells(D);
  }

  auto* cellbuf = cell_buf.data();
  auto* cells = valid_cell_objects.data();
  Cell* prev_cells = previous->data();

  const auto sz = static_cast<int>(valid_cell_objects.size());
  const auto cnt = sz / chunk;
  for (int i = 0; i < cnt * chunk; i += chunk) {
    apply_cell_stride<chunk>(&prev_cells[i], cellbuf, &cells[i], difference, D, sz-i);
  }

  for (int i = cnt * chunk; i < sz; i += chunk) {
    const auto& L = D->MapCoordBounds;
    auto c = std::min(chunk, (sz - cnt * chunk));
    parse_cells(cellbuf, &cells[i], c, L, sz-i);
    if (!(std::memcmp(cellbuf, &prev_cells[i], c * sizeof(Cell)) == 0)) {
      update_modified_cells(cellbuf, &prev_cells[i], c, difference);
    }
  }
}

// TODO(shmocz): save only the utilized cells
void ra2::parse_MapData(ra2yrproto::ra2yr::MapData* dst, MapClass* src,
                        ra2::abi::ABIGameMD* abi) {
  auto* M = src;
  auto L = M->MapCoordBounds;
  auto sz = (L.Right + 1) * (L.Bottom + 1);
  auto* map_data = dst;
  map_data->set_width(L.Right + 1);
  map_data->set_height(L.Bottom + 1);
  auto* m = map_data->mutable_cells();
  if (m->size() != sz) {
    m->Clear();
    for (int i = 0; i < sz; i++) {
      m->Add();
    }
  }

  for (int j = 0; j <= L.Bottom; j++) {
    for (int i = 0; i <= L.Right; i++) {
      CellStruct coords{static_cast<i16>(i), static_cast<i16>(j)};
      auto* src_cell = M->TryGetCellAt(coords);

      if (src_cell != nullptr) {
        auto& c = m->at((L.Right + 1) * j + i);
        c.set_land_type(
            static_cast<ra2yrproto::ra2yr::LandType>(src_cell->LandType));
        c.set_height(src_cell->Height);
        c.set_level(src_cell->Level);
        c.set_radiation_level(src_cell->RadLevel);
        c.set_overlay_data(src_cell->OverlayData);
        if (src_cell->FirstObject != nullptr) {
          c.mutable_objects()->Clear();
          auto* o = c.add_objects();
          o->set_pointer_self(reinterpret_cast<u32>(src_cell->FirstObject));
        }
        if (c.land_type() == ra2yrproto::ra2yr::LandType::LAND_TYPE_Tiberium) {
          c.set_tiberium_value(
              ra2::abi::CellClass_GetContainedTiberiumValue::call(
                  abi, reinterpret_cast<std::uintptr_t>(src_cell)));
        }
        c.set_shrouded(ra2::abi::CellClass_IsShrouded::call(abi, src_cell));
        c.set_passability(src_cell->Passability);
        c.set_wall_owner_index(src_cell->WallOwnerIndex);
        c.set_overlay_type_index(src_cell->OverlayTypeIndex);
      }
    }
  }
}

template <typename T>
static void parse_EventList(
    gpb::RepeatedPtrField<ra2yrproto::ra2yr::Event>* dst, T* list) {
  if (dst->size() != list->Count) {
    dst->Clear();

    for (auto i = 0; i < list->Count; i++) {
      (void)dst->Add();
    }
  }
  EventListUtil::apply(list, [dst](const EventEntry& e) {
    auto& it = dst->at(e.index);
    ra2::EventParser P(e.e, &it, e.timing);
    P.parse();
    return false;
  });
}

void ra2::parse_EventLists(ra2yrproto::ra2yr::GameState* G,
                           ra2yrproto::ra2yr::EventListsSnapshot* ES,
                           std::size_t max_size) {
  parse_EventList(G->mutable_out_list(), &EventClass::OutList.get());
  parse_EventList(G->mutable_do_list(), &EventClass::DoList.get());
  parse_EventList(G->mutable_megamission_list(),
                  &EventClass::MegaMissionList.get());
  auto* L = ES->mutable_lists();
  auto* F = ES->mutable_frame();

  // append
  ra2yrproto::ra2yr::EventLists EL;
  EL.mutable_out_list()->CopyFrom(G->out_list());
  EL.mutable_do_list()->CopyFrom(G->do_list());
  EL.mutable_megamission_list()->CopyFrom(G->megamission_list());
  // remove first if size exceeded
  if (L->size() >= static_cast<int>(max_size)) {
    L->erase(L->begin());
    F->erase(F->begin());
  }
  L->Add()->CopyFrom(EL);
  F->Add(G->current_frame());
}

void ra2::parse_prerequisiteGroups(ra2yrproto::ra2yr::PrerequisiteGroups* T) {
  auto& R = RulesClass::Instance;
  auto f = [](auto& L, auto* d) {
    auto IT = abi::DVCIterator(&L);
    for (auto id : IT) {
      d->Add(id);
    }
  };

  f(R->PrerequisiteProc, T->mutable_proc());
  f(R->PrerequisiteTech, T->mutable_tech());
  f(R->PrerequisiteRadar, T->mutable_radar());
  f(R->PrerequisiteBarracks, T->mutable_barracks());
  f(R->PrerequisiteFactory, T->mutable_factory());
  f(R->PrerequisitePower, T->mutable_power());
}

void ra2::parse_HouseClass(ra2yrproto::ra2yr::House* dst,
                           const HouseClass* src) {
  dst->set_array_index(src->ArrayIndex);
  dst->set_current_player(src->IsInPlayerControl);
  dst->set_defeated(src->Defeated);
  dst->set_is_game_over(src->IsGameOver);
  dst->set_is_loser(src->IsLoser);
  dst->set_is_winner(src->IsWinner);
  dst->set_money(src->Balance);
  dst->set_power_drain(src->PowerDrain);
  dst->set_power_output(src->PowerOutput);
  dst->set_start_credits(src->StartingCredits);
  dst->set_self(reinterpret_cast<std::uintptr_t>(src));
  dst->set_name(src->PlainName);
  dst->set_faction(src->Type->ID);
  dst->set_type_array_index(src->Type->ArrayIndex);
  dst->set_allied_infiltrated(src->Side0TechInfiltrated);
  dst->set_soviet_infiltrated(src->Side1TechInfiltrated);
  dst->set_third_infiltrated(src->Side2TechInfiltrated);
  dst->set_is_human_player(src->IsHumanPlayer);
  dst->set_allies_mask(src->Allies.data);
  dst->set_economy_telemetry_version(1U);
  dst->set_credits_spent(static_cast<u32>(src->CreditsSpent));
  dst->set_harvested_credits(static_cast<u32>(src->HarvestedCredits));
  dst->set_cost_multiplier(src->CostMultiplier);
  dst->set_build_time_multiplier(src->BuildTimeMultiplier);
  // IHouse is the +0x24 COM subobject, Available_Money is __stdcall and takes
  // that adjusted interface pointer. Verified 0x4F6990 reads only the four
  // storage amounts, resource values, country IncomeMult and cash Balance.
  // Do not call the YRpp virtual stub, or pass HouseClass* unadjusted.
  using AvailableMoneyFn = int (__stdcall *)(const void*);
  const auto available = reinterpret_cast<AvailableMoneyFn>(0x4F6990U)(
      reinterpret_cast<const unsigned char*>(src) + 0x24U);
  dst->set_available_money(available);
  dst->set_storage_credits(static_cast<std::int64_t>(available) - src->Balance);
}

void ra2::parse_Factories(
    gpb::RepeatedPtrField<ra2yrproto::ra2yr::Factory>* dst) {
  auto* D = FactoryClass::Array.get();
  if (dst->size() != D->Count) {
    ra2yrcpp::protocol::fill_repeated_empty(dst, D->Count);
  }

  for (int i = 0; i < D->Count; i++) {
    auto* I = D->Items[i];
    auto& O = dst->at(i);
    O.set_object(reinterpret_cast<u32>(I->Object));
    O.set_owner(reinterpret_cast<u32>(I->Owner));
    O.set_progress_timer(I->Production.Value);
    O.set_on_hold(I->OnHold);
    O.set_completed(O.progress_timer() == cfg::PRODUCTION_STEPS);
    O.set_self(reinterpret_cast<u32>(I));
    O.set_balance(I->Balance);
    O.set_original_balance(I->OriginalBalance);
    O.set_is_suspended(I->IsSuspended);
    O.set_is_manual(I->IsManual);
    O.set_production_rate(I->Production.Rate);
    O.set_production_step(I->Production.Step);
    // These timer methods are inline scalar arithmetic, not engine calls.
    O.set_production_time_left(I->Production.Timer.GetTimeLeft());
    O.set_production_timer_ticking(I->Production.Timer.IsTicking());
    // DemandProduction 0x4C9DDE..0x4C9DED writes GetActualCost(owner) to both
    // factory Balance and its object's Value (+0x300). OriginalBalance is not
    // initialized by that path. This scalar preserves the paid order's actual
    // discount without invoking a cost getter or recomputing today's price.
    O.set_total_cost(I->Object != nullptr ? I->Object->Value : 0);
    auto A = ra2::abi::DVCIterator(&I->QueuedObjects);
    O.clear_queued_objects();
    for (auto* p : A) {
      O.add_queued_objects(reinterpret_cast<u32>(p));
    }
  }
}

gpb::RepeatedPtrField<ra2yrproto::ra2yr::ObjectTypeClass>*
ra2::parse_AbstractTypeClasses(
    gpb::RepeatedPtrField<ra2yrproto::ra2yr::ObjectTypeClass>* T,
    ra2::abi::ABIGameMD* abi) {
  auto [D, T_] = init_arrays<AbstractTypeClass>(T);

  for (int i = 0; i < D->Count; i++) {
    // TODO: UB?
    ra2::TypeClassParser P({abi, D->Items[i]}, &T->at(i));
    P.parse();
  }
  return T;
}

// Insert msg to repeated ptr field, resizing the field if necessary
template <typename T>
static T* try_get_message(gpb::RepeatedPtrField<T>* f, int index,
                          int capacity_increment = 10) {
  if (f->size() < (index + 1)) {
    ra2yrcpp::protocol::fill_repeated(f, capacity_increment);
  }
  return &f->at(index);
}

namespace {
using SnapshotObject = ra2yrproto::ra2yr::Object;

struct TransportManifest {
  SnapshotObject* vehicle;
  u32 first;
  int count;
};

// Team reinforcements can set Transporter on just one member of a loaded
// group. Verify the whole list against this capture before filling gaps.
// Never dereference an unverified link or retain it across captures.
static void complete_transporters(
    gpb::RepeatedPtrField<SnapshotObject>* objects,
    const std::vector<TransportManifest>& manifests) {
  if (manifests.empty()) return;
  std::vector<SnapshotObject*> hidden;
  for (auto& o : *objects) {
    if (o.in_limbo() && !o.on_map() && o.health() > 0 &&
        (o.object_type() == ra2yrproto::ra2yr::ABSTRACT_TYPE_INFANTRY ||
         o.object_type() == ra2yrproto::ra2yr::ABSTRACT_TYPE_UNIT)) {
      hidden.push_back(&o);
    }
  }
  std::sort(hidden.begin(), hidden.end(), [](const auto* a, const auto* b) {
    return a->pointer_self() < b->pointer_self();
  });
  struct Claim {
    SnapshotObject* rider;
    u32 vehicle;
  };
  std::vector<Claim> claims;
  for (const auto& m : manifests) {
    if (m.count <= 0 || size_t(m.count) > hidden.size()) continue;
    const auto start = claims.size();
    const auto vehicle = m.vehicle->pointer_self();
    auto ptr = m.first;
    for (int j = 0; j < m.count && ptr; ++j) {
      auto it = std::lower_bound(hidden.begin(), hidden.end(), ptr,
          [](const auto* o, u32 p) { return o->pointer_self() < p; });
      if (it == hidden.end() || (*it)->pointer_self() != ptr) break;
      auto* rider = *it;
      if (rider->pointer_house() != m.vehicle->pointer_house() ||
          (rider->transporter() && rider->transporter() != vehicle)) break;
      claims.push_back({rider, vehicle});
      ptr = reinterpret_cast<u32>(reinterpret_cast<const ObjectClass*>(ptr)->NextObject);
    }
    // This excludes short lists, long lists, stale pointers and cycles.
    if (ptr || claims.size() - start != size_t(m.count)) claims.resize(start);
  }
  if (claims.empty()) return;
  std::sort(claims.begin(), claims.end(), [](const Claim& a, const Claim& b) {
    return a.rider->pointer_self() < b.rider->pointer_self();
  });
  for (size_t i = 1; i < claims.size(); ++i) {
    if (claims[i - 1].rider == claims[i].rider) return;
  }
  for (const auto& c : claims) {
    if (!c.rider->transporter()) c.rider->set_transporter(c.vehicle);
  }
}
}  // namespace

template <typename T, typename D>
int parse_object_array(ra2::abi::ABIGameMD* abi, T* src,
                       gpb::RepeatedPtrField<D>* dst, int j,
                       std::vector<TransportManifest>& manifests) {
  ra2yrproto::ra2yr::Object* O = nullptr;
  for (int i = 0; i < src->Count; i++) {
    if (O == nullptr) {
      O = try_get_message(dst, j);
    }
    try {
      ra2::ClassParser P({abi, src->Items[i]}, O);
      P.parse();
      if (O->object_type() == ra2yrproto::ra2yr::ABSTRACT_TYPE_UNIT &&
          O->on_map() && !O->in_limbo() && O->health() > 0) {
        const auto& hold = src->Items[i]->Passengers;
        if (hold.NumPassengers > 0 && hold.FirstPassenger) {
          manifests.push_back({O, reinterpret_cast<u32>(hold.FirstPassenger),
                               hold.NumPassengers});
        }
      }
      j++;
      O = nullptr;
    } catch (...) {
    }
  }
  return j;
}

void ra2::parse_Objects(ra2yrproto::ra2yr::GameState* G,
                        ra2::abi::ABIGameMD* abi) {
  std::vector<TransportManifest> manifests;
  auto* H = G->mutable_objects();
  (void)ra2yrcpp::protocol::truncate(
      H, parse_object_array(abi, TechnoClass::Array.get(), H, 0, manifests));
  complete_transporters(H, manifests);
}

void ra2::parse_HouseClasses(ra2yrproto::ra2yr::GameState* G) {
  // A process-local session nonce is enough for the panel/bot cache boundary.
  // It is telemetry only: never written into engine state or included in CRCs.
  static std::uint64_t session_id =
      (static_cast<std::uint64_t>(::GetCurrentProcessId()) << 32U) |
      static_cast<std::uint64_t>(::GetTickCount());
  static const ScenarioClass* scenario = ScenarioClass::Instance.get();
  static u32 last_frame = G->current_frame();
  const auto* current_scenario = ScenarioClass::Instance.get();
  if (current_scenario != scenario || G->current_frame() < last_frame) {
    ++session_id;
    scenario = current_scenario;
  }
  last_frame = G->current_frame();
  G->set_economy_session_id(session_id);
  auto [D, H] = init_arrays<HouseClass>(G->mutable_houses());

  for (int i = 0; i < D->Count; i++) {
    ra2::parse_HouseClass(&H->at(i), D->Items[i]);
  }
}

ra2yrproto::ra2yr::ObjectTypeClass* ra2::find_type_class(
    gpb::RepeatedPtrField<ra2yrproto::ra2yr::ObjectTypeClass>* types,
    ra2yrproto::ra2yr::AbstractType rtti_id, int array_index) {
  if (array_index < 0 || rtti_id == ra2yrproto::ra2yr::ABSTRACT_TYPE_NONE) {
    return nullptr;
  }
  auto e = std::find_if(types->begin(), types->end(), [&](const auto& v) {
    return v.array_index() == array_index && v.type() == rtti_id;
  });
  return e != types->end() ? &(*e) : nullptr;
}

bool ra2::is_local(const gpb::RepeatedPtrField<ra2yrproto::ra2yr::House>& H) {
  return std::count_if(H.begin(), H.end(),
                       [](const auto& h) { return h.is_human_player(); }) == 1;
}
