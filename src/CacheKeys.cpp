// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "CacheKeys.h"

#include <algorithm>
#include <set>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include <mtxclient/crypto/client.hpp>

#include "Logging.h"

namespace cache_keys {

std::map<std::string, UserKeyCache>
collectKeyUpdates(const mtx::responses::QueryKeys &keyQuery)
{
    std::map<std::string, UserKeyCache> updates;

    for (const auto &[user, keys] : keyQuery.device_keys)
        updates[user].device_keys = keys;
    for (const auto &[user, keys] : keyQuery.master_keys)
        updates[user].master_keys = keys;
    for (const auto &[user, keys] : keyQuery.user_signing_keys)
        updates[user].user_signing_keys = keys;
    for (const auto &[user, keys] : keyQuery.self_signing_keys)
        updates[user].self_signing_keys = keys;

    return updates;
}

std::optional<UserKeyCache>
applyKeyUpdate(const std::string &user,
               const std::string &sync_token,
               const UserKeyCache &update,
               const std::optional<UserKeyCache> &existing)
{
    auto updateToWrite = update;

    if (existing) {
        updateToWrite     = *existing;
        auto last_changed = updateToWrite.last_changed;
        // skip if we are tracking this and expect it to be up to date with the last
        // sync token
        if (!last_changed.empty() && last_changed != sync_token) {
            nhlog::db()->debug("Not storing update for user {}, because "
                               "last_changed {}, but we fetched update for {}",
                               user,
                               last_changed,
                               sync_token);
            return std::nullopt;
        }

        if (!updateToWrite.master_keys.keys.empty() &&
            update.master_keys.keys != updateToWrite.master_keys.keys) {
            nhlog::db()->debug("Master key of {} changed:\nold: {}\nnew: {}",
                               user,
                               updateToWrite.master_keys.keys.size(),
                               update.master_keys.keys.size());
            updateToWrite.master_key_changed = true;
        }

        updateToWrite.master_keys       = update.master_keys;
        updateToWrite.self_signing_keys = update.self_signing_keys;
        updateToWrite.user_signing_keys = update.user_signing_keys;

        auto oldDeviceKeys = std::move(updateToWrite.device_keys);
        updateToWrite.device_keys.clear();

        // Don't insert keys, which we have seen once already
        for (const auto &[device_id, device_keys] : update.device_keys) {
            if (oldDeviceKeys.count(device_id) &&
                oldDeviceKeys.at(device_id).keys == device_keys.keys) {
                // this is safe, since the keys are the same
                updateToWrite.device_keys[device_id] = device_keys;
            } else {
                bool keyReused = false;
                for (const auto &[key_id, key] : device_keys.keys) {
                    (void)key_id;
                    if (updateToWrite.seen_device_keys.count(key)) {
                        nhlog::crypto()->warn("Key '{}' reused by ({}: {})", key, user, device_id);
                        keyReused = true;
                        break;
                    }
                    if (updateToWrite.seen_device_ids.count(device_id)) {
                        nhlog::crypto()->warn("device_id '{}' reused by ({})", device_id, user);
                        keyReused = true;
                        break;
                    }
                }

                if (!keyReused && !oldDeviceKeys.count(device_id)) {
                    // ensure the key has a valid signature from itself
                    std::string device_signing_key = "ed25519:" + device_keys.device_id;
                    if (device_id != device_keys.device_id) {
                        nhlog::crypto()->warn("device {}:{} has a different device id "
                                              "in the body: {}",
                                              user,
                                              device_id,
                                              device_keys.device_id);
                        continue;
                    }
                    if (!device_keys.signatures.count(user) ||
                        !device_keys.signatures.at(user).count(device_signing_key)) {
                        nhlog::crypto()->warn("device {}:{} has no signature", user, device_id);
                        continue;
                    }
                    if (!device_keys.keys.count(device_signing_key) ||
                        !device_keys.keys.count("curve25519:" + device_id)) {
                        nhlog::crypto()->warn(
                          "Device key has no curve25519 or ed25519 key  {}:{}", user, device_id);
                        continue;
                    }

                    if (!mtx::crypto::ed25519_verify_signature(
                          device_keys.keys.at(device_signing_key),
                          nlohmann::json(device_keys),
                          device_keys.signatures.at(user).at(device_signing_key))) {
                        nhlog::crypto()->warn(
                          "device {}:{} has an invalid signature", user, device_id);
                        continue;
                    }

                    updateToWrite.device_keys[device_id] = device_keys;
                }
            }

            for (const auto &[key_id, key] : device_keys.keys) {
                (void)key_id;
                updateToWrite.seen_device_keys.insert(key);
            }
            updateToWrite.seen_device_ids.insert(device_id);
        }
    }

    updateToWrite.updated_at = sync_token;
    return updateToWrite;
}

VerificationResult
computeVerificationStatus(const std::string &user_id,
                          const VerificationContext &context,
                          const std::optional<UserKeyCache> &ourKeys,
                          const std::optional<UserKeyCache> &theirKeys,
                          const std::optional<VerificationCache> &verification_cache)
{
    VerificationResult result;
    auto &status = result.status;

    // assume there is at least one unverified device until we have checked we have the device
    // list for that user.
    status.unverified_device_count = 1;
    status.no_keys                 = true;

    if (verification_cache)
        status.verified_devices = verification_cache->device_verified;

    const auto &local_user = context.local_user;

    crypto::Trust trustlevel = crypto::Trust::Unverified;
    if (user_id == local_user) {
        status.verified_devices.insert(context.local_device_id);
        trustlevel = crypto::Trust::Verified;
    }

    auto verifyAtLeastOneSig = [](const auto &toVerif,
                                  const std::map<std::string, std::string> &keys,
                                  const std::string &keyOwner) {
        if (!toVerif.signatures.count(keyOwner))
            return false;

        for (const auto &[key_id, signature] : toVerif.signatures.at(keyOwner)) {
            if (!keys.count(key_id))
                continue;

            if (mtx::crypto::ed25519_verify_signature(
                  keys.at(key_id), nlohmann::json(toVerif), signature))
                return true;
        }
        return false;
    };

    auto updateUnverifiedDevices = [&status](auto &theirDeviceKeys) {
        int currentVerifiedDevices = 0;
        for (const auto &device_id : status.verified_devices) {
            if (theirDeviceKeys.count(device_id))
                currentVerifiedDevices++;
        }
        status.unverified_device_count =
          static_cast<int>(theirDeviceKeys.size()) - currentVerifiedDevices;
    };

    try {
        if (theirKeys)
            status.no_keys = false;

        if (!ourKeys || !theirKeys) {
            return result;
        }

        // Update verified devices count to count without cross-signing
        updateUnverifiedDevices(theirKeys->device_keys);

        {
            auto &mk           = ourKeys->master_keys;
            std::string dev_id = "ed25519:" + context.local_device_id;
            if (!mk.signatures.count(local_user) || !mk.signatures.at(local_user).count(dev_id)) {
                nhlog::crypto()->debug("We have not verified our own master key");
                return result;
            }
            if (!context.local_ed25519_key)
                throw std::runtime_error("local olm identity key unavailable");
            if (!mtx::crypto::ed25519_verify_signature(*context.local_ed25519_key,
                                                       nlohmann::json(mk),
                                                       mk.signatures.at(local_user).at(dev_id))) {
                nhlog::crypto()->debug("We have not verified our own master key");
                return result;
            }
        }

        auto master_keys = ourKeys->master_keys.keys;

        if (user_id != local_user) {
            bool theirMasterKeyVerified =
              verifyAtLeastOneSig(ourKeys->user_signing_keys, master_keys, local_user) &&
              verifyAtLeastOneSig(
                theirKeys->master_keys, ourKeys->user_signing_keys.keys, local_user);

            if (theirMasterKeyVerified)
                trustlevel = crypto::Trust::Verified;
            else if (!theirKeys->master_key_changed)
                trustlevel = crypto::Trust::TOFU;
            else {
                return result;
            }

            master_keys = theirKeys->master_keys.keys;
        }

        status.user_verified = trustlevel;
        if (!verifyAtLeastOneSig(theirKeys->self_signing_keys, master_keys, user_id))
            return result;

        for (const auto &[device, device_key] : theirKeys->device_keys) {
            (void)device;
            try {
                auto identkey = device_key.keys.at("curve25519:" + device_key.device_id);
                if (verifyAtLeastOneSig(device_key, theirKeys->self_signing_keys.keys, user_id)) {
                    status.verified_devices.insert(device_key.device_id);
                    status.verified_device_keys[identkey] = trustlevel;
                }
            } catch (...) {
            }
        }

        updateUnverifiedDevices(theirKeys->device_keys);
        return result;
    } catch (std::exception &e) {
        nhlog::db()->error("Failed to calculate verification status of {}: {}", user_id, e.what());
        result.cacheable = false;
        return result;
    }
}

std::optional<UserKeyCache>
filterVerifiedMemberKeys(const UserKeyCache &keys, const VerificationStatus &verification)
{
    if (verification.user_verified != crypto::Trust::Verified &&
        verification.verified_devices.empty())
        return std::nullopt;

    UserKeyCache filtered = keys;
    filtered.device_keys.clear();

    for (const auto &[device_id, device_keys] : keys.device_keys) {
        auto curve25519 = device_keys.keys.find("curve25519:" + device_id);
        if (curve25519 == device_keys.keys.end())
            continue;

        auto trust = verification.verified_device_keys.find(curve25519->second);
        if (trust == verification.verified_device_keys.end() ||
            trust->second != crypto::Trust::Verified)
            continue;

        if (device_id != device_keys.device_id)
            continue;

        if (std::find(verification.verified_devices.begin(),
                      verification.verified_devices.end(),
                      device_id) == verification.verified_devices.end())
            continue;

        filtered.device_keys.emplace(device_id, device_keys);
    }

    if (filtered.device_keys.empty())
        return std::nullopt;

    return filtered;
}

DeviceVerificationUpdatePlan
planDeviceVerificationUpdate(DeviceChange change,
                             const std::string &user_id,
                             const std::string &local_user,
                             DeviceWriteResult writeResult,
                             const std::map<std::string, VerificationStatus> &cachedStatuses)
{
    DeviceVerificationUpdatePlan plan;

    if (change == DeviceChange::Verify && writeResult == DeviceWriteResult::AlreadyVerified) {
        plan.skip = true;
        return plan;
    }

    const bool isLocal    = user_id == local_user;
    plan.clearAllStatuses = isLocal;

    if (isLocal) {
        if (change == DeviceChange::Unverify) {
            // Unverify keeps the unique local user even if its status was not cached.
            for (const auto &[user, status] : cachedStatuses) {
                (void)status;
                plan.usersToNotify.push_back(user);
            }
            plan.usersToNotify.push_back(user_id);
        } else {
            for (const auto &[user, status] : cachedStatuses) {
                (void)status;
                plan.usersToNotify.push_back(user);
            }
        }
    } else {
        plan.usersToNotify.push_back(user_id);
    }

    std::set<std::string> seen;
    for (const auto &user : plan.usersToNotify) {
        if (seen.insert(user).second)
            plan.usersToPrecompute.push_back(user);
    }

    return plan;
}

}
