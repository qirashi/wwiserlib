#pragma once

#include "bank_builder.h"

#include <cstdint>

// Small synthetic banks shared by tests.

// CAkParameterNodeBase::SetNodeBaseParams of v135 with everything off (30 bytes).
inline void node_base_params(BankBuilder& b, std::uint32_t parent_id) {
    b.u8(0).u8(0);                     // NodeInitialFxParams: no override, no effects
    b.u8(0);                           // bOverrideAttachmentParams
    b.u32(0).u32(parent_id);           // OverrideBusId, DirectParentID
    b.u8(0);                           // priority bits
    b.u8(0).u8(0);                     // empty prop bundles
    b.u8(0);                           // PositioningParams: no override
    b.u8(0).u32(0);                    // AuxParams, reflectionsAuxBus
    b.u8(0).u8(0).u16(0).u8(0).u8(0);  // AdvSettingsParams
    b.u8(0).u8(0);                     // StateChunk: no props, no groups
    b.u16(0);                          // InitialRTPC
}

// Event 1001 -> play action 2002 -> random container 3003 -> sound 4004 -> media 5005.
// Media 6006 isn't used by any object; DATA is aligned to 16 like Wwise does.
inline BankBuilder event_to_media_bank() {
    BankBuilder didx;
    didx.u32(5005).u32(0).u32(4);
    didx.u32(6006).u32(16).u32(5);
    BankBuilder data;
    data.tag("RIFF").zeros(12).tag("WAVE!");

    BankBuilder hirc;
    hirc.u32(4);
    hirc.u8(0x04).u32(9).u32(1001).u8(1).u32(2002);  // CAkEvent
    hirc.u8(0x03).u32(18).u32(2002).u16(0x0403);     // CAkActionPlay
    hirc.u32(3003).u8(0).u8(0).u8(0).u8(0x04).u32(1);

    hirc.u8(0x05).u32(76).u32(3003);  // CAkRanSeqCntr
    node_base_params(hirc, 0);
    hirc.u16(0).u16(0).u16(0);            // loop count and modifiers
    hirc.u32(0).u32(0).u32(0);            // transition times (0.0f)
    hirc.u16(0).u8(0).u8(0).u8(0).u8(0);  // avoid repeat, modes, flags
    hirc.u32(1).u32(4004);                // Children
    hirc.u16(1).u32(4004).u32(50000);     // CAkPlayList

    hirc.u8(0x02).u32(48).u32(4004);  // CAkSound
    hirc.u32(0x00040001).u8(0);       // Vorbis, Data/bnk
    hirc.u32(5005).u32(4).u8(0);      // AkMediaInformation
    node_base_params(hirc, 3003);

    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("DIDX", didx).chunk("DATA", data).chunk("HIRC", hirc);
    return bank;
}
