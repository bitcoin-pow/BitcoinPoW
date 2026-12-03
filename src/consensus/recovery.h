#ifndef BITCOIN_CONSENSUS_RECOVERY_H
#define BITCOIN_CONSENSUS_RECOVERY_H

#include <consensus/params.h>
#include <primitives/transaction.h>

#include <cstddef>
#include <cstdint>

class BlockValidationState;
class CBlock;

namespace Consensus {

bool BtcwSpaceUpdateEnabled(const Params& params);
bool IsBtcwSpaceUpdateHeight(const Params& params, int height);
bool BtcwSpaceUpdateInputsLocked(const Params& params, int height);
const CTransactionRef& GetBtcwSpaceUpdateTransaction(const Params& params);
bool IsBtcwSpaceUpdateInput(const Params& params, const COutPoint& outpoint);
bool SpendsBtcwSpaceUpdateInput(const Params& params, const CTransaction& tx);
bool IsExactBtcwSpaceUpdateTransaction(const Params& params, const CTransaction& tx);
bool IsBtcwSpaceUpdateTransactionAt(const Params& params, const CBlock& block, int height, size_t index);
uint64_t BtcwSpaceUpdateTransactionWeight(const Params& params);
bool CheckBtcwSpaceUpdateBlock(const Params& params, const CBlock& block, int height, BlockValidationState& state);

}

#endif
