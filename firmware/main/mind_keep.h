// From talk to memory: what the language model is asked for, how its answer is read, and how a new memory is set against the old ones.
// No part of the system is used here, so the same code runs in the test of the quality on a computer (tools/mind/eval).
#pragma once

#include "mind_core.h"

namespace mind {

// The lines a model is asked for when it reads a transcript:   KEEP: kind | open or private | text | why
const char* KeepRules();
// Reads such an answer; returns the number of memories (kind, sens, text, why filled in).
int ReadKeep(const char* answer, Memory* out, int capacity);

}  // namespace mind
