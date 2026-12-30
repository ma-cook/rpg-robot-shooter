#include "core/DamageSystem.hpp"

#include <algorithm>

void DamageSystem::registerEntity(Damageable& entity) {
    if (!registered_.insert(&entity).second) {
        return;  // already registered
    }
    entity.registered = true;
    if (entity.maxHealth <= 0.0f) {
        entity.maxHealth = entity.health;
    }
    entities_.push_back(&entity);
    if (entity.maxShield > 0.0f) shieldedEntities_.push_back(&entity);
    raycastEntitiesDirty_ = true;
}

void DamageSystem::unregister(Damageable& entity) {
    if (!entity.registered) return;
    entity.registered = false;
    registered_.erase(&entity);
    auto swapErase = [](std::vector<Damageable*>& vec, Damageable* target) {
        for (size_t i = vec.size(); i-- > 0;) {
            if (vec[i] == target) {
                vec[i] = vec.back();
                vec.pop_back();
                return;
            }
        }
    };
    swapErase(entities_, &entity);
    if (entity.maxShield > 0.0f) swapErase(shieldedEntities_, &entity);
    raycastEntitiesDirty_ = true;
}

void DamageSystem::markRaySpatiallyIndexed(Damageable& entity) {
    entity.raySpatiallyIndexed = true;
    raycastEntitiesDirty_ = true;
}

const std::vector<Damageable*>& DamageSystem::raycastEntities() const {
    if (raycastEntitiesDirty_) {
        raycastEntities_.clear();
        raycastCombatEntities_.clear();
        raycastEntities_.reserve(256);
        raycastCombatEntities_.reserve(64);
        for (Damageable* entity : entities_) {
            if (entity != nullptr && !entity->raySpatiallyIndexed) {
                raycastEntities_.push_back(entity);
                if (!entity->isDebris) {
                    raycastCombatEntities_.push_back(entity);
                }
            }
        }
        raycastEntitiesDirty_ = false;
    }
    return raycastEntities_;
}

const std::vector<Damageable*>& DamageSystem::raycastCombatEntities() const {
    if (raycastEntitiesDirty_) {
        (void)raycastEntities();
    }
    return raycastCombatEntities_;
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
            ++navigationRevision_;
            Vector3 bMin{};
            Vector3 bMax{};
            if (!entity.rayBounds(bMin, bMax)) {
                const Vector3 c = entity.worldCenter();
                bMin = Vector3{c.x - 2.0f, c.y - 2.0f, c.z - 2.0f};
                bMax = Vector3{c.x + 2.0f, c.y + 2.0f, c.z + 2.0f};
            }
            navDirtyBoxes_.push_back(NavDirtyBox{bMin, bMax, bMax.y > 4.5f});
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
