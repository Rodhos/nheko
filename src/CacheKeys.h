// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <map>
#include <optional>
#include <string>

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

}
