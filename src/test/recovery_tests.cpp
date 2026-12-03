#include <boost/test/unit_test.hpp>

#include <coins.h>
#include <consensus/amount.h>
#include <consensus/consensus.h>
#include <consensus/recovery.h>
#include <consensus/validation.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <uint256.h>
#include <undo.h>
#include <validation.h>

#include <limits>

int ApplyTxInUndo(Coin&& undo, CCoinsViewCache& view, const COutPoint& out);
void UpdateCoins(const CTransaction& tx, CCoinsViewCache& inputs, CTxUndo& txundo, int nHeight);

namespace {

const uint256 HASH_TWO{"0000000000000000000000000000000000000000000000000000000000000002"};

CTransactionRef MakeRecoveryTransaction()
{
    CMutableTransaction tx;
    tx.vin.emplace_back(COutPoint{Txid::FromUint256(uint256::ONE), 0});
    tx.vin.emplace_back(COutPoint{Txid::FromUint256(HASH_TWO), 1});
    tx.vout.emplace_back(3 * COIN, CScript{} << OP_TRUE);
    return MakeTransactionRef(std::move(tx));
}

Consensus::Params MakeRecoveryParams(const CTransactionRef& recovery)
{
    Consensus::Params params;
    params.btcw_space_update = Consensus::BtcwSpaceUpdateParams{
        .lock_height = 40,
        .height = 42,
        .target_multiplier = 10000,
        .transition_blocks = 18,
        .transaction = recovery,
    };
    return params;
}

CBlock MakeRecoveryBlock(const CTransactionRef& recovery)
{
    CBlock block;
    block.hashPrevBlock = uint256::ONE;
    block.nNonce = CURRENT_MINING_NONCE;
    block.vtx = {
        MakeTransactionRef(CMutableTransaction{}),
        MakeTransactionRef(CMutableTransaction{}),
        recovery,
    };
    return block;
}

}

BOOST_AUTO_TEST_SUITE(recovery_tests)

BOOST_AUTO_TEST_CASE(disabled_recovery_is_inert)
{
    Consensus::Params params;
    const CTransactionRef recovery{MakeRecoveryTransaction()};
    CBlock block{MakeRecoveryBlock(recovery)};
    BlockValidationState state;

    BOOST_CHECK(!Consensus::BtcwSpaceUpdateEnabled(params));
    BOOST_CHECK(!Consensus::IsBtcwSpaceUpdateHeight(params, 42));
    BOOST_CHECK(!Consensus::SpendsBtcwSpaceUpdateInput(params, *recovery));
    BOOST_CHECK(Consensus::CheckBtcwSpaceUpdateBlock(params, block, 42, state));
}

BOOST_AUTO_TEST_CASE(malformed_update_parameters_are_disabled)
{
    const CTransactionRef recovery{MakeRecoveryTransaction()};

    {
        Consensus::Params params{MakeRecoveryParams(recovery)};
        params.btcw_space_update->target_multiplier = 0;
        BOOST_CHECK(!Consensus::BtcwSpaceUpdateEnabled(params));
    }
    {
        Consensus::Params params{MakeRecoveryParams(recovery)};
        params.btcw_space_update->transition_blocks = 0;
        BOOST_CHECK(!Consensus::BtcwSpaceUpdateEnabled(params));
    }
    {
        Consensus::Params params{MakeRecoveryParams(recovery)};
        params.btcw_space_update->lock_height = 0;
        params.btcw_space_update->height = 0;
        BOOST_CHECK(!Consensus::BtcwSpaceUpdateEnabled(params));
    }
    {
        Consensus::Params params{MakeRecoveryParams(recovery)};
        params.btcw_space_update->height = std::numeric_limits<int>::max();
        params.btcw_space_update->transition_blocks = 1;
        BOOST_CHECK(!Consensus::BtcwSpaceUpdateEnabled(params));
    }
    {
        Consensus::Params params{MakeRecoveryParams(recovery)};
        params.btcw_space_update->lock_height = params.btcw_space_update->height + 1;
        BOOST_CHECK(!Consensus::BtcwSpaceUpdateEnabled(params));
    }
    {
        Consensus::Params params{MakeRecoveryParams(recovery)};
        params.btcw_space_update->transaction.reset();
        BOOST_CHECK(!Consensus::BtcwSpaceUpdateEnabled(params));
    }
}

BOOST_AUTO_TEST_CASE(exact_recovery_block)
{
    const CTransactionRef recovery{MakeRecoveryTransaction()};
    const Consensus::Params params{MakeRecoveryParams(recovery)};
    CBlock block{MakeRecoveryBlock(recovery)};
    BlockValidationState state;

    BOOST_CHECK(Consensus::BtcwSpaceUpdateEnabled(params));
    BOOST_CHECK(Consensus::IsBtcwSpaceUpdateHeight(params, 42));
    BOOST_CHECK(!Consensus::BtcwSpaceUpdateInputsLocked(params, 39));
    BOOST_CHECK(Consensus::BtcwSpaceUpdateInputsLocked(params, 40));
    BOOST_CHECK(Consensus::BtcwSpaceUpdateInputsLocked(params, 42));
    BOOST_CHECK(!Consensus::BtcwSpaceUpdateInputsLocked(params, 43));
    BOOST_CHECK(Consensus::IsBtcwSpaceUpdateInput(params, recovery->vin[0].prevout));
    BOOST_CHECK(Consensus::SpendsBtcwSpaceUpdateInput(params, *recovery));
    BOOST_CHECK(Consensus::IsExactBtcwSpaceUpdateTransaction(params, *recovery));
    BOOST_CHECK(Consensus::IsBtcwSpaceUpdateTransactionAt(params, block, 42, 2));
    BOOST_CHECK_EQUAL(
        Consensus::BtcwSpaceUpdateTransactionWeight(params),
        GetTransactionWeight(*recovery));
    BOOST_CHECK(Consensus::CheckBtcwSpaceUpdateBlock(params, block, 42, state));
}

BOOST_AUTO_TEST_CASE(recovery_only_applies_once)
{
    const CTransactionRef recovery{MakeRecoveryTransaction()};
    const Consensus::Params params{MakeRecoveryParams(recovery)};
    CBlock block;
    BlockValidationState before_state;
    BlockValidationState after_state;

    BOOST_CHECK(Consensus::CheckBtcwSpaceUpdateBlock(params, block, 41, before_state));
    BOOST_CHECK(Consensus::CheckBtcwSpaceUpdateBlock(params, block, 43, after_state));
}

BOOST_AUTO_TEST_CASE(recovery_inputs_are_locked_before_activation)
{
    const CTransactionRef recovery{MakeRecoveryTransaction()};
    const Consensus::Params params{MakeRecoveryParams(recovery)};
    CBlock block;
    CMutableTransaction spend;
    spend.vin.emplace_back(recovery->vin[0].prevout);
    spend.vout.emplace_back(COIN, CScript{} << OP_TRUE);
    block.vtx.push_back(MakeTransactionRef(std::move(spend)));

    BlockValidationState before_lock_state;
    BlockValidationState locked_state;
    BlockValidationState after_state;
    BOOST_CHECK(Consensus::CheckBtcwSpaceUpdateBlock(params, block, 39, before_lock_state));
    BOOST_CHECK(!Consensus::CheckBtcwSpaceUpdateBlock(params, block, 40, locked_state));
    BOOST_CHECK_EQUAL(
        locked_state.GetRejectReason(),
        "bad-btcw-space-update-premature-spend");
    BOOST_CHECK(Consensus::CheckBtcwSpaceUpdateBlock(params, block, 43, after_state));
}

BOOST_AUTO_TEST_CASE(recovery_requires_position_and_bytes)
{
    const CTransactionRef recovery{MakeRecoveryTransaction()};
    const Consensus::Params params{MakeRecoveryParams(recovery)};

    {
        CBlock block{MakeRecoveryBlock(recovery)};
        block.vtx.pop_back();
        BlockValidationState state;
        BOOST_CHECK(!Consensus::CheckBtcwSpaceUpdateBlock(params, block, 42, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-btcw-space-update-missing");
    }

    {
        CBlock block{MakeRecoveryBlock(recovery)};
        block.vtx[2].reset();
        BlockValidationState state;
        BOOST_CHECK(!Consensus::CheckBtcwSpaceUpdateBlock(params, block, 42, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-btcw-space-update-transaction");
    }

    {
        CBlock block{MakeRecoveryBlock(recovery)};
        std::swap(block.vtx[1], block.vtx[2]);
        BlockValidationState state;
        BOOST_CHECK(!Consensus::CheckBtcwSpaceUpdateBlock(params, block, 42, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-btcw-space-update-transaction");
    }

    {
        CMutableTransaction mutated{*recovery};
        mutated.vout[0].nValue -= 1;
        CBlock block{MakeRecoveryBlock(MakeTransactionRef(std::move(mutated)))};
        BlockValidationState state;
        BOOST_CHECK(!Consensus::CheckBtcwSpaceUpdateBlock(params, block, 42, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-btcw-space-update-transaction");
    }

    {
        CMutableTransaction mutated{*recovery};
        mutated.vin[0].scriptSig = CScript{} << OP_TRUE;
        CBlock block{MakeRecoveryBlock(MakeTransactionRef(std::move(mutated)))};
        BlockValidationState state;
        BOOST_CHECK(!Consensus::CheckBtcwSpaceUpdateBlock(params, block, 42, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-btcw-space-update-transaction");
    }

    {
        CMutableTransaction mutated{*recovery};
        mutated.vin[0].scriptWitness.stack.push_back({1});
        CBlock block{MakeRecoveryBlock(MakeTransactionRef(std::move(mutated)))};
        BlockValidationState state;
        BOOST_CHECK(!Consensus::CheckBtcwSpaceUpdateBlock(params, block, 42, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-btcw-space-update-transaction");
    }
}

BOOST_AUTO_TEST_CASE(recovery_rejects_conflicting_transactions)
{
    const CTransactionRef recovery{MakeRecoveryTransaction()};
    const Consensus::Params params{MakeRecoveryParams(recovery)};
    CBlock block{MakeRecoveryBlock(recovery)};

    CMutableTransaction conflict;
    conflict.vin.emplace_back(recovery->vin[0].prevout);
    conflict.vout.emplace_back(COIN, CScript{} << OP_TRUE);
    block.vtx.push_back(MakeTransactionRef(std::move(conflict)));

    BlockValidationState state;
    BOOST_CHECK(!Consensus::CheckBtcwSpaceUpdateBlock(params, block, 42, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-btcw-space-update-conflict");
}

BOOST_AUTO_TEST_CASE(recovery_preserves_supply_and_undo)
{
    const CTransactionRef recovery{MakeRecoveryTransaction()};
    CCoinsView base;
    CCoinsViewCache view{&base};
    view.AddCoin(recovery->vin[0].prevout, Coin{CTxOut{COIN, CScript{} << OP_TRUE}, 1, false}, false);
    view.AddCoin(recovery->vin[1].prevout, Coin{CTxOut{2 * COIN, CScript{} << OP_TRUE}, 1, false}, false);

    CTxUndo undo;
    UpdateCoins(*recovery, view, undo, 42);

    BOOST_CHECK(view.AccessCoin(recovery->vin[0].prevout).IsSpent());
    BOOST_CHECK(view.AccessCoin(recovery->vin[1].prevout).IsSpent());
    const COutPoint recovered_outpoint{recovery->GetHash(), 0};
    BOOST_CHECK_EQUAL(view.AccessCoin(recovered_outpoint).out.nValue, 3 * COIN);
    BOOST_REQUIRE_EQUAL(undo.vprevout.size(), 2);

    BOOST_CHECK(view.SpendCoin(recovered_outpoint));
    for (size_t index{undo.vprevout.size()}; index > 0; --index) {
        BOOST_CHECK_EQUAL(
            ApplyTxInUndo(std::move(undo.vprevout[index - 1]), view, recovery->vin[index - 1].prevout),
            DISCONNECT_OK);
    }

    BOOST_CHECK(view.AccessCoin(recovered_outpoint).IsSpent());
    BOOST_CHECK_EQUAL(view.AccessCoin(recovery->vin[0].prevout).out.nValue, COIN);
    BOOST_CHECK_EQUAL(view.AccessCoin(recovery->vin[1].prevout).out.nValue, 2 * COIN);
}

BOOST_AUTO_TEST_SUITE_END()
