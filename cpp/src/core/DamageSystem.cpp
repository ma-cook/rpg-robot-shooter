#include "core/DamageSystem.hpp"

#include <algorithm>

namespace {
void swapPopSlot(std::vector<Damageable*>& vec, int32_t Damageable::* slotField,
                 Damageable& entity) {
    const int32_t idx = entity.*slotField;
    if (idx < 0 || static_cast<size_t>(idx) >= vec.size()) {
        entity.*slotField = -1;
        return;
    }
    Damageable* last = vec.back();
    vec[static_cast<size_t>(idx)] = last;
    if (last != nullptr && last != &entity) {
        last->*slotField = idx;
    }
    vec.pop_back();
    entity.*slotField = -1;
}
}  // namespace

void DamageSystem::registerEntity(Damageable& entity) {
    if (entity.registered) return;  // already registered (O(1))
    entity.registered = true;
    if (entity.maxHealth <= 0.0f) {
        entity.maxHealth = entity.health;
    }
    entity.entitySlot = static_cast<int32_t>(entities_.size());
    entities_.push_back(&entity);
    if (entity.maxShield > 0.0f) {
        entity.shieldedSlot = static_cast<int32_t>(shieldedEntities_.size());
        shieldedEntities_.push_back(&entity);
    } else {
        entity.shieldedSlot = -1;
    }
    if (!entity.raySpatiallyIndexed) {
        entity.raycastSlot = static_cast<int32_t>(raycastEntities_.size());
        raycastEntities_.push_back(&entity);
        if (!entity.isDebris) {
            entity.raycastCombatSlot = static_cast<int32_t>(raycastCombatEntities_.size());
            raycastCombatEntities_.push_back(&entity);
        } else {
            entity.raycastCombatSlot = -1;
        }
    } else {
        entity.raycastSlot = -1;
        entity.raycastCombatSlot = -1;
    }
}

void DamageSystem::unregister(Damageable& entity) {
    if (!entity.registered) return;
    entity.registered = false;
    swapPopSlot(entities_, &Damageable::entitySlot, entity);
    if (entity.shieldedSlot >= 0) {
        swapPopSlot(shieldedEntities_, &Damageable::shieldedSlot, entity);
    }
    if (entity.raycastSlot >= 0) {
        swapPopSlot(raycastEntities_, &Damageable::raycastSlot, entity);
    }
    if (entity.raycastCombatSlot >= 0) {
        swapPopSlot(raycastCombatEntities_, &Damageable::raycastCombatSlot, entity);
    }
}

void DamageSystem::markRaySpatiallyIndexed(Damageable& entity) {
    entity.raySpatiallyIndexed = true;
    if (entity.raycastSlot >= 0) {
        swapPopSlot(raycastEntities_, &Damageable::raycastSlot, entity);
    }
    if (entity.raycastCombatSlot >= 0) {
        swapPopSlot(raycastCombatEntities_, &Damageable::raycastCombatSlot, entity);
    }
}

bool DamageSystem::applyDamage(Damageable& entity, float amount, const Vector3& hitPoint,
                               RobotPart part, bool isWeaponFire) {
    if (!isAlive(entity)) return false;
    const float healthBefore = entity.health;

    const float dmg = std::max(0.0f, amount);
    if (dmg <= 0.0f) return false;
    entity.lastDamageWasWeaponFire = isWeaponFire;

    // Power-surge shield invulnerability: absorb 100% of incoming weapons fire
    // with zero shield drain and zero hull bleed-through while flashing shields.
    if (isWeaponFire && entity.shieldInvulnerableTimer > 0.0f && entity.maxShield > 0.0f) {
        entity.takeShieldDamage(dmg, hitPoint);
        entity.takeDamage(0.0f, hitPoint);
        return true;
    }

    // Shields absorb damage before it reaches any body section. The leftover
    // (if any) carries into the struck part/health.
    float remaining = dmg;
    float shieldAbsorbed = 0.0f;
    if (entity.shield > 0.0f) {
        shieldAbsorbed = std::min(entity.shield, remaining);
        entity.shield -= shieldAbsorbed;
        remaining -= shieldAbsorbed;
    }
    // Any damage to a robot's shield or body cancels the recharge delay.
    entity.shieldRechargeTimer = 0.0f;
    if (shieldAbsorbed > 0.0f) {
        entity.takeShieldDamage(shieldAbsorbed, hitPoint);
    }

    if (part == RobotPart::None) {
        entity.health = std::max(0.0f, entity.health - remaining);
        entity.takeDamage(remaining, hitPoint);
    } else if (remaining > 0.0f) {
        // Sectional hit: the entity owns its own health bookkeeping (robots
        // route the post-shield damage into the struck body section).
        entity.takePartDamage(part, remaining, hitPoint);
    } else {
        // Fully absorbed: report the hit so the target can flash, but leave
        // the struck section untouched.
        entity.takeDamage(0.0f, hitPoint);
    }

    if (entity.health <= 0.0f) {
        if (healthBefore > 0.0f && entity.affectsNavigation) {
            Vector3 bMin{};
            Vector3 bMax{};
            if (!entity.rayBounds(bMin, bMax)) {
                const Vector3 c = entity.worldCenter();
                bMin = Vector3{c.x - 2.0f, c.y - 2.0f, c.z - 2.0f};
                bMax = Vector3{c.x + 2.0f, c.y + 2.0f, c.z + 2.0f};
            }
            notifyNavigationDirtyBox(bMin, bMax, entity.affectsElevatedNavigation);
        }
        for (auto& listener : deathListeners_) {
            listener(entity);
        }
    }
    return true;
}

void DamageSystem::update(float dt) {
    if (dt <= 0.0f) return;

    for (Damageable* entity : shieldedEntities_) {
        if (entity == nullptr || entity->health <= 0.0f) continue;

        if (entity->shieldInvulnerableTimer > 0.0f) {
            entity->shieldInvulnerableTimer =
                std::max(0.0f, entity->shieldInvulnerableTimer - dt);
        }

        // Shield recharge: delayed until the no-damage window elapses.
        if (entity->maxShield > 0.0f) {
            entity->shieldRechargeTimer += dt;
            if (entity->shieldRechargeTimer >= entity->shieldRechargeDelay &&
                entity->shield < entity->maxShield) {
                entity->shield = std::min(entity->maxShield,
                                          entity->shield + entity->shieldRechargeRate * dt);
            }
        }

        // Laser energy: regenerates immediately, no delay.
        if (entity->maxEnergy > 0.0f && entity->energy < entity->maxEnergy) {
            entity->energy = std::min(entity->maxEnergy,
                                      entity->energy + entity->energyRegenRate * dt);
        }
    }
}

bool DamageSystem::isAlive(const Damageable& entity) const {
    return entity.registered && entity.health > 0.0f;
}

float DamageSystem::getHealth(const Damageable& entity) const {
    return isAlive(entity) ? entity.health : 0.0f;
}

float DamageSystem::getShield(const Damageable& entity) const {
    return isAlive(entity) ? entity.shield : 0.0f;
}

float DamageSystem::getEnergy(const Damageable& entity) const {
    return isAlive(entity) ? entity.energy : 0.0f;
}

bool DamageSystem::spendEnergy(Damageable& entity, float amount) {
    if (!isAlive(entity) || entity.maxEnergy <= 0.0f) return false;
    if (entity.energy < amount) return false;
    entity.energy -= amount;
    return true;
}

void DamageSystem::addDeathListener(std::function<void(Damageable&)> listener) {
    if (listener) {
        deathListeners_.push_back(std::move(listener));
    }
}
