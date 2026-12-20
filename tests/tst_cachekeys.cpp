// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <memory>
#include <optional>

#include <QtTest>

#include <nlohmann/json.hpp>

#include <mtx/common.hpp>
#include <mtx/responses/crypto.hpp>
#include <mtxclient/crypto/client.hpp>

#include "CacheKeys.h"
#include "Logging.h"

namespace {
struct TestDevice
{
    std::shared_ptr<mtx::crypto::OlmClient> client;
    mtx::crypto::DeviceKeys keys;
};

TestDevice
makeDevice(const std::string &user, const std::string &device)
{
    auto client = std::make_shared<mtx::crypto::OlmClient>(user, device);
    client->create_new_account();
    auto request = client->create_upload_keys_request();
    return {client, request.device_keys};
}

void
addCrossSignature(mtx::crypto::DeviceKeys &keys,
                  const std::string &signerUser,
                  const std::string &signingSeed)
{
    nlohmann::json body = keys;
    body.erase("signatures");
    body.erase("unsigned");

    auto signer = mtx::crypto::PkSigning::from_seed(signingSeed);
    keys.signatures[signerUser]["ed25519:" + signer.public_key()] = signer.sign(body.dump());
}

void
signMasterKeyByUser(mtx::crypto::CrossSigningKeys &masterKey,
                    const std::string &signerUser,
                    const std::string &signingSeed)
{
    nlohmann::json body = masterKey;
    body.erase("signatures");
    body.erase("unsigned");

    auto signer = mtx::crypto::PkSigning::from_seed(signingSeed);
    masterKey.signatures[signerUser]["ed25519:" + signer.public_key()] = signer.sign(body.dump());
}

UserKeyCache
makeKeyCache(const mtx::crypto::OlmClient::CrossSigningSetup &setup,
             const mtx::crypto::DeviceKeys &device)
{
    UserKeyCache cache;
    cache.master_keys                   = setup.master_key;
    cache.self_signing_keys             = setup.self_signing_key;
    cache.user_signing_keys             = setup.user_signing_key;
    cache.device_keys[device.device_id] = device;
    return cache;
}
}

class CacheKeysTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void firstUpdatePreservesLegacyInsert();
    void validatesDeviceSignaturesAndTracksSeenKeys();
    void rejectsOutdatedSyncToken();
    void detectsMasterKeyChanges();
    void computesVerifiedStatusForOtherUser();
    void computesTofuAndChangedMasterKeyStatus();
};

void
CacheKeysTest::initTestCase()
{
    nhlog::init(QString(), QString(), false);
}

void
CacheKeysTest::firstUpdatePreservesLegacyInsert()
{
    const std::string user = "@alice:example.org";
    auto device            = makeDevice(user, "ALICE");

    mtx::responses::QueryKeys query;
    query.device_keys[user][device.keys.device_id] = device.keys;

    const auto updates = cache_keys::collectKeyUpdates(query);
    QCOMPARE(updates.size(), std::size_t(1));

    const auto written = cache_keys::applyKeyUpdate(user, "sync1", updates.at(user), std::nullopt);
    QVERIFY(written.has_value());
    QCOMPARE(written->updated_at, std::string("sync1"));
    QVERIFY(written->last_changed.empty());
    QVERIFY(written->device_keys.count("ALICE"));
    QVERIFY(written->seen_device_keys.empty());
    QVERIFY(written->seen_device_ids.empty());
}

void
CacheKeysTest::validatesDeviceSignaturesAndTracksSeenKeys()
{
    const std::string user = "@alice:example.org";
    const std::string sync = "sync1";

    auto first  = makeDevice(user, "FIRST");
    auto second = makeDevice(user, "SECOND");
    auto third  = makeDevice(user, "THIRD");

    mtx::responses::QueryKeys query;
    query.device_keys[user][first.keys.device_id] = first.keys;
    auto existing                                 = cache_keys::applyKeyUpdate(
      user, sync, cache_keys::collectKeyUpdates(query).at(user), std::nullopt);
    QVERIFY(existing.has_value());

    mtx::responses::QueryKeys secondBatch;
    secondBatch.device_keys[user][first.keys.device_id]  = first.keys;
    secondBatch.device_keys[user][second.keys.device_id] = second.keys;

    // A valid self-signed new device is accepted and its keys are tracked.
    auto updated = cache_keys::applyKeyUpdate(
      user, sync, cache_keys::collectKeyUpdates(secondBatch).at(user), existing);
    QVERIFY(updated.has_value());
    QVERIFY(updated->device_keys.count("FIRST"));
    QVERIFY(updated->device_keys.count("SECOND"));
    QVERIFY(updated->seen_device_keys.count(second.keys.keys.at("ed25519:SECOND")));
    QVERIFY(updated->seen_device_ids.count("SECOND"));

    // A device reusing a seen key is rejected.
    mtx::responses::QueryKeys reusedQuery;
    reusedQuery.device_keys[user][third.keys.device_id]           = second.keys;
    reusedQuery.device_keys[user][third.keys.device_id].device_id = "THIRD";
    auto reused                                                   = cache_keys::applyKeyUpdate(
      user, sync, cache_keys::collectKeyUpdates(reusedQuery).at(user), updated);
    QVERIFY(reused.has_value());
    QVERIFY(!reused->device_keys.count("THIRD"));

    // A device with a bad self-signature is rejected.
    auto badSig = makeDevice(user, "BADSIG");
    auto sigIt  = badSig.keys.signatures.at(user).find("ed25519:BADSIG");
    QVERIFY(sigIt != badSig.keys.signatures.at(user).end());
    sigIt->second[0] = sigIt->second[0] == 'A' ? 'B' : 'A';

    mtx::responses::QueryKeys badSigQuery;
    badSigQuery.device_keys[user][badSig.keys.device_id] = badSig.keys;
    auto rejected                                        = cache_keys::applyKeyUpdate(
      user, sync, cache_keys::collectKeyUpdates(badSigQuery).at(user), updated);
    QVERIFY(rejected.has_value());
    QVERIFY(!rejected->device_keys.count("BADSIG"));
}

void
CacheKeysTest::rejectsOutdatedSyncToken()
{
    const std::string user = "@alice:example.org";
    auto device            = makeDevice(user, "ALICE");

    UserKeyCache existing;
    existing.last_changed = "sync2";
    existing.updated_at   = "sync1";

    mtx::responses::QueryKeys query;
    query.device_keys[user][device.keys.device_id] = device.keys;

    const auto updates = cache_keys::collectKeyUpdates(query);
    QVERIFY(!cache_keys::applyKeyUpdate(user, "sync1", updates.at(user), existing).has_value());
    QVERIFY(cache_keys::applyKeyUpdate(user, "sync2", updates.at(user), existing).has_value());
}

void
CacheKeysTest::detectsMasterKeyChanges()
{
    const std::string user = "@alice:example.org";
    auto alice             = makeDevice(user, "ALICE");
    auto oldSetup          = alice.client->create_crosssigning_keys();
    auto newSetup          = alice.client->create_crosssigning_keys();
    QVERIFY(oldSetup.has_value());
    QVERIFY(newSetup.has_value());

    UserKeyCache existing = makeKeyCache(*oldSetup, alice.keys);
    existing.last_changed = "sync1";

    UserKeyCache update;
    update.master_keys       = newSetup->master_key;
    update.self_signing_keys = newSetup->self_signing_key;
    update.user_signing_keys = newSetup->user_signing_key;

    auto written = cache_keys::applyKeyUpdate(user, "sync1", update, existing);
    QVERIFY(written.has_value());
    QVERIFY(written->master_key_changed);
    QCOMPARE(written->master_keys.keys, newSetup->master_key.keys);
}

void
CacheKeysTest::computesVerifiedStatusForOtherUser()
{
    const std::string aliceUser = "@alice:example.org";
    const std::string bobUser   = "@bob:example.org";

    auto alice = makeDevice(aliceUser, "ALICE");
    auto bob   = makeDevice(bobUser, "BOB");

    auto aliceSetup = alice.client->create_crosssigning_keys();
    auto bobSetup   = bob.client->create_crosssigning_keys();
    QVERIFY(aliceSetup.has_value());
    QVERIFY(bobSetup.has_value());

    signMasterKeyByUser(bobSetup->master_key, aliceUser, aliceSetup->private_user_signing_key);
    addCrossSignature(bob.keys, bobUser, bobSetup->private_self_signing_key);

    const auto aliceKeys = makeKeyCache(*aliceSetup, alice.keys);
    const auto bobKeys   = makeKeyCache(*bobSetup, bob.keys);

    cache_keys::VerificationContext context;
    context.local_user        = aliceUser;
    context.local_device_id   = "ALICE";
    context.local_ed25519_key = alice.client->identity_keys().ed25519;

    const auto result =
      cache_keys::computeVerificationStatus(bobUser, context, aliceKeys, bobKeys, std::nullopt);
    QVERIFY(result.cacheable);
    QCOMPARE(result.status.user_verified, crypto::Trust::Verified);
    QCOMPARE(result.status.unverified_device_count, 0);
    QVERIFY(!result.status.no_keys);
    QVERIFY(result.status.verified_devices.count("BOB"));
    QCOMPARE(result.status.verified_device_keys.at(bob.keys.keys.at("curve25519:BOB")),
             crypto::Trust::Verified);
}

void
CacheKeysTest::computesTofuAndChangedMasterKeyStatus()
{
    const std::string aliceUser = "@alice:example.org";
    const std::string bobUser   = "@bob:example.org";

    auto alice = makeDevice(aliceUser, "ALICE");
    auto bob   = makeDevice(bobUser, "BOB");

    auto aliceSetup = alice.client->create_crosssigning_keys();
    auto bobSetup   = bob.client->create_crosssigning_keys();
    QVERIFY(aliceSetup.has_value());
    QVERIFY(bobSetup.has_value());

    addCrossSignature(bob.keys, bobUser, bobSetup->private_self_signing_key);

    const auto aliceKeys = makeKeyCache(*aliceSetup, alice.keys);
    auto bobKeys         = makeKeyCache(*bobSetup, bob.keys);

    cache_keys::VerificationContext context;
    context.local_user        = aliceUser;
    context.local_device_id   = "ALICE";
    context.local_ed25519_key = alice.client->identity_keys().ed25519;

    auto tofu =
      cache_keys::computeVerificationStatus(bobUser, context, aliceKeys, bobKeys, std::nullopt);
    QVERIFY(tofu.cacheable);
    QCOMPARE(tofu.status.user_verified, crypto::Trust::TOFU);
    QCOMPARE(tofu.status.unverified_device_count, 0);

    bobKeys.master_key_changed = true;
    auto changed =
      cache_keys::computeVerificationStatus(bobUser, context, aliceKeys, bobKeys, std::nullopt);
    QVERIFY(changed.cacheable);
    QCOMPARE(changed.status.user_verified, crypto::Trust::Unverified);
    QVERIFY(changed.status.unverified_device_count > 0);
}

QTEST_GUILESS_MAIN(CacheKeysTest)

#include "tst_cachekeys.moc"
