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

bool DamageSystem::applyDamage(Damageable& entity, float amount, const Vector3& hitPoint) {
    if (!isAlive(entity)) return false;

    const float dmg = std::max(0.0f, amount);
    entity.health = std::max(0.0f, entity.health - dmg);
    entity.takeDamage(dmg, hitPoint);

    if (entity.health <= 0.0f) {
        for (auto& listener : deathListeners_) {
            listener(entity);
        }
    }
    return true;
}

bool DamageSystem::isAlive(const Damageable& entity) const {
    return std::find(entities_.begin(), entities_.end(), &entity) != entities_.end() &&
           entity.health > 0.0f;
}

float DamageSystem::getHealth(const Damageable& entity) const {
    return isAlive(entity) ? entity.health : 0.0f;
}

void DamageSystem::addDeathListener(std::function<void(Damageable&)> listener) {
    if (listener) {
        deathListeners_.push_back(std::move(listener));
    }
}
