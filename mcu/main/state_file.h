#pragma once
/* SD card file for one native save state ("<rom>.state", ".state2", ".state3").
 *
 * A 64-byte little-endian header followed by the engine payload:
 * - Game Boy / Game Boy Color: the FPGA snapshot slot exactly as gb_savestates
 *   wrote it to PSRAM (8-byte engine header, 128 internal 64-bit registers,
 *   WRAM, VRAM, OAM, HRAM, then cartridge RAM).
 * - Game Gear: 57 blocks of 1 KiB from gg_state_engine (block 0 header and
 *   registers, then work RAM, cartridge RAM and VRAM).
 * - Atari Lynx: 65 blocks of 1 KiB, MiSTer AtariLynx's savestate image as
 *   lynx_state_engine stages it (header, registers, 64 KiB RAM). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    kStateFileHeaderSize = 64,
    kStateFileVersion = 1,
    /* Engine header signature in payload bytes 4..7 (gb_savestates STATESIZE). */
    kStateFileEngineSignature = 0xB0CE,
    /* Game Boy state layout, reported by the GB core in native status bits 11..8
     * (snapshot_control LAYOUT). Layout 0 and 1 are the original layout and keep
     * the plain signature in the file header; layout N >= 2 is stored as
     * (N << 16) | 0xB0CE, so a file only loads on a core with the same layout. */
    kStateFileGameBoyLayoutShift = 16,
    kStateFileCoreBytes = 8 + 128 * 8 + 32768 + 16384 + 160 + 128,
    kStateFileMaxRamSize = 128 * 1024,
    kStateFileSlotSize = 256 * 1024,
    /* Game Gear payload: bytes 4,5 = 'g','g', byte 6 = layout version 1. */
    kStateFileGameGearSignature = 0x00026767, /* 'g','g', layout 2 (32 KiB cart RAM) */
    kStateFileGameGearPayload = 57 * 1024,
    /* Lynx payload: bytes 4..7 = MiSTer STATESIZE (16640 32-bit words). */
    kStateFileLynxSignature = 0x00004100,
    kStateFileLynxPayload = 65 * 1024,
    /* NES payload: bytes 4..7 = the trimmed MiSTer image size (nes_savestates.sv). */
    kStateFileNesSignature = 0x00001500,
    kStateFileNesPayload = 21 * 1024,
};

typedef enum {
    kStateEngine_GameBoy = 0,
    kStateEngine_GameGear = 1,
    kStateEngine_Lynx = 2,
    kStateEngine_NES = 3,
} StateEngine_t;

typedef struct {
    char Title[16];
    uint32_t RomSize;
    uint32_t RamSize;
    uint16_t GlobalChecksum;
    uint8_t CartType;
    uint8_t Engine; /* StateEngine_t; 0 (Game Boy) when left unset */
    uint8_t Layout; /* Game Boy only: the running core's state layout (0 = original) */
} StateFileGame_t;

typedef enum {
    kStateFile_Ok,
    kStateFile_BadMagic,
    kStateFile_BadVersion,
    kStateFile_BadHeaderCrc,
    kStateFile_WrongGame,
    kStateFile_BadLength,
    kStateFile_BadEngine,
    kStateFile_BadLayout, /* Game Boy state from a core with another state layout */
} StateFileResult_t;

/* Bytes the Game Boy engine writes for a game with this much cartridge RAM. */
uint32_t StateFile_PayloadLength(uint32_t RamSize);
/* Header engine signature for this game's engine and, for Game Boy, layout. */
uint32_t StateFile_GameSignature(const StateFileGame_t *pGame);
/* Payload bytes for this game's engine. */
uint32_t StateFile_GamePayloadLength(const StateFileGame_t *pGame);

void StateFile_EncodeHeader(const StateFileGame_t *pGame, uint32_t PayloadLength,
                            uint32_t PayloadCrc,
                            uint8_t Header[kStateFileHeaderSize]);

/* Checks everything except the payload CRC, which the caller verifies while
 * streaming. On success *pPayloadLength and *pPayloadCrc are filled in. */
StateFileResult_t StateFile_DecodeHeader(const uint8_t Header[kStateFileHeaderSize],
                                         const StateFileGame_t *pGame,
                                         uint32_t *pPayloadLength,
                                         uint32_t *pPayloadCrc);

/* The first payload block must carry the engine signature. */
bool StateFile_PayloadSignatureOk(const uint8_t *pPayload, size_t Size);
bool StateFile_GamePayloadSignatureOk(const StateFileGame_t *pGame,
                                      const uint8_t *pPayload, size_t Size);

/* Halcyon: the play time in the game when the state was made, and for auto saves
 * which one is newer. In header bytes 48 to 59, which earlier firmware leaves at
 * zero and ignores. GetStamp on a header without one: not timed, order 0. */
typedef struct { bool Timed; uint32_t Seconds, Order; } StateFileStamp_t;
void StateFile_SetStamp(uint8_t Header[kStateFileHeaderSize], const StateFileStamp_t *pStamp);
void StateFile_GetStamp(const uint8_t Header[kStateFileHeaderSize], StateFileStamp_t *pStamp);

uint32_t StateFile_Crc32(uint32_t Crc, const uint8_t *pData, size_t Size);

const char *StateFile_ResultName(StateFileResult_t Result);
