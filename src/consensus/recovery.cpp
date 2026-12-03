#include <consensus/recovery.h>

#include <consensus/validation.h>
#include <policy/policy.h>
#include <primitives/block.h>
#include <tinyformat.h>

#include <algorithm>
#include <limits>

namespace Consensus {

bool BtcwSpaceUpdateEnabled(const Params& params)
{
    return params.btcw_space_update.has_value() &&
           params.btcw_space_update->lock_height >= 0 &&
           params.btcw_space_update->lock_height <= params.btcw_space_update->height &&
           params.btcw_space_update->height > 0 &&
           params.btcw_space_update->height < std::numeric_limits<int>::max() &&
           params.btcw_space_update->target_multiplier > 0 &&
           params.btcw_space_update->transition_blocks > 0 &&
           params.btcw_space_update->height <=
               std::numeric_limits<int>::max() - params.btcw_space_update->transition_blocks &&
           params.btcw_space_update->transaction != nullptr;
}

bool IsBtcwSpaceUpdateHeight(const Params& params, int height)
{
    return BtcwSpaceUpdateEnabled(params) && params.btcw_space_update->height == height;
}

bool BtcwSpaceUpdateInputsLocked(const Params& params, int height)
{
    return BtcwSpaceUpdateEnabled(params) &&
           height >= params.btcw_space_update->lock_height &&
           height <= params.btcw_space_update->height;
}

const CTransactionRef& GetBtcwSpaceUpdateTransaction(const Params& params)
{
    static const CTransactionRef EMPTY{};
    return BtcwSpaceUpdateEnabled(params) ? params.btcw_space_update->transaction : EMPTY;
}

bool IsBtcwSpaceUpdateInput(const Params& params, const COutPoint& outpoint)
{
    const CTransactionRef& recovery{GetBtcwSpaceUpdateTransaction(params)};
    return recovery && std::ranges::any_of(recovery->vin, [&](const CTxIn& input) {
        return input.prevout == outpoint;
    });
}

bool SpendsBtcwSpaceUpdateInput(const Params& params, const CTransaction& tx)
{
    return std::ranges::any_of(tx.vin, [&](const CTxIn& input) {
        return IsBtcwSpaceUpdateInput(params, input.prevout);
    });
}

bool IsExactBtcwSpaceUpdateTransaction(const Params& params, const CTransaction& tx)
{
    const CTransactionRef& recovery{GetBtcwSpaceUpdateTransaction(params)};
    return recovery && *recovery == tx;
}

bool IsBtcwSpaceUpdateTransactionAt(const Params& params, const CBlock& block, int height, size_t index)
{
    if (!IsBtcwSpaceUpdateHeight(params, height) ||
        index != 2 ||
        index >= block.vtx.size() ||
        !block.vtx[index]) {
        return false;
    }
    return IsExactBtcwSpaceUpdateTransaction(params, *block.vtx[index]);
}

uint64_t BtcwSpaceUpdateTransactionWeight(const Params& params)
{
    const CTransactionRef& recovery{GetBtcwSpaceUpdateTransaction(params)};
    return recovery ? GetTransactionWeight(*recovery) : 0;
}

bool CheckBtcwSpaceUpdateBlock(const Params& params, const CBlock& block, int height, BlockValidationState& state)
{
    if (BtcwSpaceUpdateInputsLocked(params, height) &&
        !IsBtcwSpaceUpdateHeight(params, height)) {
        for (const CTransactionRef& tx : block.vtx) {
            if (tx && SpendsBtcwSpaceUpdateInput(params, *tx)) {
                return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "bad-btcw-space-update-premature-spend",
                                     "block spends a locked BTCW-SPACE Update input before activation");
            }
        }
    }

    if (!IsBtcwSpaceUpdateHeight(params, height)) return true;

    if (block.vtx.size() < 3) {
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-btcw-space-update-missing",
                             "BTCW-SPACE Update block is missing the mandatory transaction at index 2");
    }
    if (!IsBtcwSpaceUpdateTransactionAt(params, block, height, 2)) {
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-btcw-space-update-transaction",
                             "BTCW-SPACE Update transaction bytes or position do not match consensus");
    }

    for (size_t index{0}; index < block.vtx.size(); ++index) {
        if (index != 2 && block.vtx[index] &&
            SpendsBtcwSpaceUpdateInput(params, *block.vtx[index])) {
            return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                 "bad-btcw-space-update-conflict",
                                 strprintf("transaction at index %u conflicts with BTCW-SPACE Update inputs", index));
        }
    }
    return true;
}

}
