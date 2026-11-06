#pragma once

#include <wwiser/node.h>

// Bank chunk parsers (CAkBankMgr::Process*Chunk). Internal.

namespace wwiser::detail {

// Reads one chunk: tag, size and contents (CAkBankMgr::LoadBank loop body).
void parse_chunk(Object& chunk);

// First chunk of ancient banks (v14 and older), which has no size.
void parse_akbk_chunk(Object& chunk);

// HIRC: list of hierarchy objects (hirc.cpp).
void process_hirc_chunk(Object& chunk);
// One object of that list: type, size and contents.
void process_hirc_item(Object& item);

// Project settings, usually in Init.bnk (settings.cpp).
void process_global_settings_chunk(Object& chunk);  // STMG
void process_env_settings_chunk(Object& chunk);     // ENVS
void process_fx_params_chunk(Object& chunk);        // FXPR, v26-48

}  // namespace wwiser::detail
