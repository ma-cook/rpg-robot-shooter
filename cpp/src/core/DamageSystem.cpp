#include "core/DamageSystem.hpp"

#include <algorithm>

void DamageSystem::registerEntity(Damageable& entity) {
    if (std::find(entities_.begin(), entities_.end(), &entity) != entities_.end()) {
        return;  // already registered
    }
    if (entity.maxHealth <= 0.0f) {
        entity.maxHealth = entity.health;
    }
    entities_.push_back(&entity);
}

void DamageSystem::unregister(Damageable& entity) {
    std::erase(entities_, &entity);
}

bool DamageSystem::applyDamage(Damageable& entity, float amount, const Vector3& hitPoint,
                               RobotPart part) {
    if (!isAlive(entity)) return false;

    const float dmg = std::max(0.0f, amount);
    if (dmg <= 0.0f) return false;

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
        for (auto& listener : deathListeners_) {
            listener(entity);
        }
    }
    return true;
}

void DamageSystem::update(float dt) {
    if (dt <= 0.0f) return;

    for (Damageable* entity : entities_) {
        if (entity == nullptr || entity->maxShield <= 0.0f || entity->health <= 0.0f) {
            continue;
        }
        entity->shieldRechargeTimer += dt;
        if (entity->shieldRechargeTimer < entity->shieldRechargeDelay ||
            entity->shield >= entity->maxShield) {
            continue;
        }
        entity->shield = std::min(entity->maxShield,
                                  entity->shield + entity->shieldRechargeRate * dt);
    }
}

bool DamageSystem::isAlive(const Damageable& entity) const {
    return std::find(entities_.begin(), entities_.end(), &entity) != entities_.end() &&
           entity.health > 0.0f;
}

float DamageSystem::getHealth(const Damageable& entity) const {
    return isAlive(entity) ? entity.health : 0.0f;
}

float DamageSystem::getShield(const Damageable& entity) const {
    return isAlive(entity) ? entity.shield : 0.0f;
}

void DamageSystem::addDeathListener(std::function<void(Damageable&)> listener) {
    if (listener) {
        deathListeners_.push_back(std::move(listener));
    }
}
