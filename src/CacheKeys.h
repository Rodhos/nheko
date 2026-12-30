// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include <mtx/responses/crypto.hpp>

#include "CacheCryptoStructs.h"

namespace cache_keys {

std::map<std::string, UserKeyCache>
collectKeyUpdates(const mtx::responses::QueryKeys &keyQuery);

//! Returns std::nullopt when the update has to be discarded for an outdated sync token.
std::optional<UserKeyCache>
applyKeyUpdate(const std::string &user,
               const std::string &sync_token,
               const UserKeyCache &update,
               const std::optional<UserKeyCache> &existing);

struct VerificationContext
{
    std::string local_user;
    std::string local_device_id;
    std::optional<std::string> local_ed25519_key;
};

struct VerificationResult
{
    VerificationStatus status;
    bool cacheable = true;
};

VerificationResult
computeVerificationStatus(const std::string &user_id,
                          const VerificationContext &context,
                          const std::optional<UserKeyCache> &ourKeys,
                          const std::optional<UserKeyCache> &theirKeys,
                          const std::optional<VerificationCache> &verification_cache);

std::optional<UserKeyCache>
filterVerifiedMemberKeys(const UserKeyCache &keys, const VerificationStatus &verification);

enum class DeviceChange
{
    Verify,
    Unverify,
};

enum class DeviceWriteResult
{
    AlreadyVerified,
    Written,
    Failed,
};

struct DeviceVerificationUpdatePlan
{
    bool skip             = false;
    bool clearAllStatuses = false;
    std::vector<std::string> usersToNotify;
    std::vector<std::string> usersToPrecompute;
};

struct DeviceVerificationUpdateResult
{
    DeviceVerificationUpdatePlan plan;
    bool precomputeAttempted = false;
    bool precomputeSucceeded = false;
    std::string precomputeError;
};

DeviceVerificationUpdatePlan
planDeviceVerificationUpdate(DeviceChange change,
                             const std::string &user_id,
                             const std::string &local_user,
                             DeviceWriteResult writeResult,
                             const std::map<std::string, VerificationStatus> &cachedStatuses);

}
