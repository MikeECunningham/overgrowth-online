// Overdone extension to AngelScript. No changes to asIBinaryStream's ABI.
// SPDX-License-Identifier: Apache-2.0
#ifndef AS_INSTRUCTION_STREAM_H
#define AS_INSTRUCTION_STREAM_H

#include "angelscript.h"

BEGIN_AS_NAMESPACE

// These words contain serialized IDs, never pointers into a linked VM. Only
// a reader for an identical immutable image can reuse them. The reader owns
// the words and advances its own cursor on a successful lookup.
class asIInstructionStream : public asIBinaryStream {
   public:
    virtual bool RestoreInstructions(const asDWORD*& words, asUINT& length, asUINT& consumed) = 0;
    virtual void SaveInstructions(const asDWORD* words, asUINT length, asUINT consumed) = 0;
};

END_AS_NAMESPACE
#endif
