#!/usr/bin/env python3
"""
inspect_asb.py — Headhunter ASB script disassembler / inspector

Usage:
    inspect_asb.py <file.ASB>                  # disassemble a raw ASB file
    inspect_asb.py <archive.AHF>               # list all ASB entries in archive
    inspect_asb.py <archive.AHF> <SCRIPT/NAME.ASB>  # disassemble from archive
    inspect_asb.py <archive.AHF> --all         # disassemble every ASB in archive
    inspect_asb.py <archive.AHF> --stats       # opcode frequency across all scripts
    inspect_asb.py <archive.AHF> --json        # emit JSON for every script

Options:
    --no-data    skip the raw data-section hex dump
    --no-disasm  suppress per-instruction listing (useful with --stats)

ASB format (reverse-engineered from Headhunter DC, confirmed via Ghidra FUN_8c0dc278):

Script file layout (loaded by FUN_8c0ce51a), corrected 2026-07-17 -- fields
are read SEQUENTIALLY, not as a fixed upfront header; an earlier version of
this comment (and this file's parser) had data1_size/data2_size as part of
a 16-byte header before the instructions, which is wrong and shifted every
script's instruction stream by exactly one instruction. Ground-truthed
against the real loader and byte-exact-validated (zero leftover bytes)
against all 297 real .ASB files in the corpus:
    u32  version_magic     (compared against DAT_8c151de0 for version check)
    u32  instr_count       number of 8-byte [opcode, operand] instruction pairs
    [instr_count × { u32 opcode, u32 operand }]
    u32  data1_size        size of data section 1 (bytes)
    [data1_size bytes]
    u32  data2_size        size of data section 2 (bytes)
    [data2_size bytes]
    u8   jumptable_count   number of jump-table entries (each 8 bytes)
    [jumptable_count × { u32 event_type, u32 instr_index }]

Note: AHF-embedded ASBs start with what appears to be 0x0244 as the first word.
      This is the raw file version magic (checked against a global constant at load).

Script instance struct (0xa8 bytes, FUN_8c0ce51a):
    [0]   instr_count       number of instructions
    [1]   instr_buf         pointer to instruction buffer (instr_count * 8 bytes)
    [2]   name_buf          pointer to script name string
    [3]   data1_size
    [4]   data1_buf
    [5]   data2_size
    [6]   data2_buf
    [7]   jumptable_buf     pointer to jump table
    [8]   pc                current program counter (pointer, starts == instr_buf)
    [9]   frame_ptr_a       local var frame A
    [10]  frame_ptr_b       local var frame B
    [0x29] (byte) jumptable_count
    [0xa5] (byte) template_id (-1 = this IS the template, else = template index)

Interpreter: FUN_8c0dc278 — event dispatcher + bytecode executor.
    Outer loop: iterates all loaded scripts (table at DAT_8c295eac, count DAT_8c151d3c)
    FUN_8c0ce44c(script, event_type) → PC pointer (or 0 if no handler for this event)
    Inner loop: executes instructions until PC==0 or opcode 0x15 (YIELD)
    After each instruction: PC += 8

Stack helpers:
    FUN_8c0dc150() → pop int
    FUN_8c0dc178() → pop float
    FUN_8c0dc162() → pop reference (address)
    FUN_8c0dc18a(v) → push int
    FUN_8c0dc1a8(v) → push float

Opcodes (confirmed from FUN_8c0dc278 switch, cases 0..0x24):
  0x00  PUSH_INT   push signed int constant (operand)
  0x01  PUSH_FLT   push 32-bit float literal (operand reinterpreted as f32)
  0x02  POP_INT    discard top int from stack
  0x03  DEREF_INT  pop address, push *(int*)addr
  0x04  DEREF_FLT  pop address, push *(float*)addr
  0x05  JMP_IF_Z   pop int; if == 0, jump to instruction index (operand)
  0x06  JMP        unconditional jump to instruction index (operand)
  0x07  CALL_API   call game-engine API #operand (function pointer table at 0x8C147D58)
  0x08  INT_ADD    pop b, pop a, push a+b
  0x09  FLT_ADD    pop b, pop a, push a+b (float)
  0x0a  INT_MUL    pop b, pop a, push a*b
  0x0b  FLT_MUL    pop b, pop a, push a*b (float)
  0x0c  INT_SUB    pop b, pop a, push a-b
  0x0d  FLT_SUB    pop b, pop a, push a-b (float, with negation via -b+a)
  0x0e  RAND_INT   pop range, pop seed, push random int
  0x0f  FLT_DIV    pop b, pop a, push a/b (float)
  0x10  MOD_INT    pop b, pop a, push a mod b (via FUN_8c123c94)
  0x11  STORE      pop address, pop value, *address = value
  0x12  NOT        pop int, push !int (logical not)
  0x13  INT_NEG    pop int, push -int
  0x14  FLT_NEG    pop float, push -float
  0x15  YIELD      suspend script (return from executor; resume next event)
  0x16  INT_GE     pop b, pop a, push a >= b
  0x17  INT_GT     pop b, pop a, push a > b
  0x18  INT_LT     pop b, pop a, push a < b
  0x19  INT_LE     pop b, pop a, push a <= b
  0x1a  FLT_LT     pop b, pop a, push a < b (float)
  0x1b  FLT_GE     pop b, pop a, push a >= b (float)
  0x1c  FLT_GT     pop b, pop a, push a > b (float)
  0x1d  FLT_LE     pop b, pop a, push a <= b (float)
  0x1e  INT_EQ     pop b, pop a, push a == b
  0x1f  INT_AND    pop b, pop a, push a != 0 && b != 0
  0x20  INT_OR     pop b, pop a, push a != 0 || b != 0
  0x22  ADDR_A     push data1_buf + operand   (operand is an offset into DATA SECTION 1)
  0x23  ADDR_B     push data2_buf + operand   (operand is an offset into DATA SECTION 2)

        CORRECTED 2026-07-31 from the interpreter itself (FUN_8c0dc278 cases
        0x22/0x23): both push `instr.operand + *(script + N)`, with N = 0x10 for
        ADDR_A and 0x18 for ADDR_B -- struct indices [4] data1_buf and [6]
        data2_buf. The previous description here ("script->frame_a/frame_b")
        was wrong: [9]/[10] are set to 0 by FUN_8c0ce51a and are not what these
        opcodes read.

        Consequence, and the reason this mattered: data1 is the zero-initialised
        read/write variable frame, data2 holds the string/constant pool. So an
        ADDR_B operand is a *direct offset into data2* and can be looked up in
        the string listing below -- but only against the `d2+` column, never the
        combined `+0x....` one. Getting that wrong shifts every lookup by
        data1_size and silently lands on a neighbouring string rather than
        failing (see todo.md entry 21).
  0x24  EVENT_ARG  push event_param4 if operand==0, else event_param5
"""

import struct, sys, os, json
from collections import Counter

ASB_MAGIC = 0x0244  # expected first word in AHF-embedded ASBs

# Opcode mnemonic table — None = unknown
MNEMONICS = {
    0x00: 'PUSH_INT',
    0x01: 'PUSH_FLT',
    0x02: 'POP_INT',
    0x03: 'DEREF_INT',
    0x04: 'DEREF_FLT',
    0x05: 'JMP_IF_Z',
    0x06: 'JMP',
    0x07: 'CALL_API',
    0x08: 'INT_ADD',
    0x09: 'FLT_ADD',
    0x0a: 'INT_MUL',
    0x0b: 'FLT_MUL',
    0x0c: 'INT_SUB',
    0x0d: 'FLT_SUB',
    0x0e: 'RAND_INT',
    0x0f: 'FLT_DIV',
    0x10: 'MOD_INT',
    0x11: 'STORE',
    0x12: 'NOT',
    0x13: 'INT_NEG',
    0x14: 'FLT_NEG',
    0x15: 'YIELD',
    0x16: 'INT_GE',
    0x17: 'INT_GT',
    0x18: 'INT_LT',
    0x19: 'INT_LE',
    0x1a: 'FLT_LT',
    0x1b: 'FLT_GE',
    0x1c: 'FLT_GT',
    0x1d: 'FLT_LE',
    0x1e: 'INT_EQ',
    0x1f: 'INT_AND',
    0x20: 'INT_OR',
    0x22: 'ADDR_A',
    0x23: 'ADDR_B',
    0x24: 'EVENT_ARG',
}

# Opcodes whose operand is a 32-bit float literal
FLOAT_OPERAND_OPS = {0x01}

# Opcodes whose operand is a jump-target instruction index
JUMP_OPS = {0x05, 0x06}

# Opcodes with no meaningful operand (always 0)
ZERO_ARG_OPS = {0x02, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e,
                0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d,
                0x1e, 0x1f, 0x20, 0x03, 0x04}

# CALL_API function pointer table (619 entries) at DC addr 0x8C147D58
# Extracted from 1ST_READ.BIN. Index = API ID operand.
API_TABLE = {
    0: 0x8c021dd0,   1: 0x8c021e04,   2: 0x8c021e40,   3: 0x8c021e84,
    4: 0x8c022038,   5: 0x8c022070,   6: 0x8c02119c,   7: 0x8c0211be,
    8: 0x8c0211d4,   9: 0x8c021210,  10: 0x8c0211ec,  11: 0x8c021250,
   12: 0x8c021270,  13: 0x8c0212a0,  14: 0x8c021508,  15: 0x8c021598,
   16: 0x8c021600,  17: 0x8c02169c,  18: 0x8c02164c,  19: 0x8c0216ec,
   20: 0x8c021754,  21: 0x8c0217c0,  22: 0x8c0217e4,  23: 0x8c021802,
   24: 0x8c021864,  25: 0x8c0218ac,  26: 0x8c0218f4,  27: 0x8c021970,
   28: 0x8c021990,  29: 0x8c0219d4,  30: 0x8c021a0c,  31: 0x8c021a34,
   32: 0x8c021a58,  33: 0x8c021a88,  34: 0x8c021ab4,  35: 0x8c021ae4,
   36: 0x8c021b08,  37: 0x8c021b38,  38: 0x8c021b84,  39: 0x8c021be0,
   40: 0x8c021c84,  41: 0x8c021cac,  42: 0x8c021cdc,  43: 0x8c021d0c,
   44: 0x8c021d38,  45: 0x8c021d7c,  46: 0x8c021da0,  47: 0x8c021fe4,
   48: 0x8c022004,  49: 0x8c021330,  50: 0x8c021370,  51: 0x8c0213b0,
   52: 0x8c0213d4,  53: 0x8c02140c,  54: 0x8c021448,  55: 0x8c021490,
   56: 0x8c0212aa,  57: 0x8c0212dc,  58: 0x8c02ab84,  59: 0x8c02ab98,
   60: 0x8c021efc,  61: 0x8c0220a8,  62: 0x8c022140,  63: 0x8c022194,
   64: 0x8c0221e4,  65: 0x8c022228,  66: 0x8c022278,  67: 0x8c0222ac,
   68: 0x8c0222f0,  69: 0x8c022334,  70: 0x8c022378,  71: 0x8c0223ac,
   72: 0x8c02243e,  73: 0x8c02245c,  74: 0x8c0223f8,  75: 0x8c022420,
   76: 0x8c022466,  77: 0x8c022480,  78: 0x8c0224b0,  79: 0x8c0224e0,
   80: 0x8c022510,  81: 0x8c022540,  82: 0x8c022574,  83: 0x8c0225cc,
   84: 0x8c0225fc,  85: 0x8c022628,  86: 0x8c022654,  87: 0x8c022680,
   88: 0x8c0228d0,  89: 0x8c022860,  90: 0x8c0226ac,  91: 0x8c022714,
   92: 0x8c022770,  93: 0x8c0227ac,  94: 0x8c022970,  95: 0x8c0229c4,
   96: 0x8c022abe,  97: 0x8c022af0,  98: 0x8c022b14,  99: 0x8c022b50,
  100: 0x8c022b94, 101: 0x8c022bc4, 102: 0x8c022c14, 103: 0x8c0230b4,
  104: 0x8c0230e4, 105: 0x8c02316c, 106: 0x8c0231a0, 107: 0x8c0231e0,
  108: 0x8c023214, 109: 0x8c023228, 110: 0x8c022c3c, 111: 0x8c022c98,
  112: 0x8c022ce8, 113: 0x8c022d38, 114: 0x8c022d88, 115: 0x8c022dc4,
  116: 0x8c022e14, 117: 0x8c022e58, 118: 0x8c022e8c, 119: 0x8c022ed0,
  120: 0x8c022f78, 121: 0x8c023020, 122: 0x8c02305c, 123: 0x8c023090,
  124: 0x8c023250, 125: 0x8c023284, 126: 0x8c0232d4, 127: 0x8c023318,
  128: 0x8c02335c, 129: 0x8c0233a0, 130: 0x8c0233e8, 131: 0x8c023450,
  132: 0x8c0234bc, 133: 0x8c023518, 134: 0x8c0235bc, 135: 0x8c023634,
  136: 0x8c023684, 137: 0x8c0236b8, 138: 0x8c023758, 139: 0x8c023794,
  140: 0x8c0237cc, 141: 0x8c023828, 142: 0x8c023888, 143: 0x8c0238a8,
  144: 0x8c02392c, 145: 0x8c023998, 146: 0x8c0239ec, 147: 0x8c023a40,
  148: 0x8c023a58, 149: 0x8c023ac0, 150: 0x8c023ad8, 151: 0x8c023b18,
  152: 0x8c023b50, 153: 0x8c023bb0, 154: 0x8c023be4, 155: 0x8c023c1c,
  156: 0x8c023c54, 157: 0x8c023c6e, 158: 0x8c023c9c, 159: 0x8c022b04,
  160: 0x8c023cc0, 161: 0x8c023d48, 162: 0x8c023d80, 163: 0x8c023e74,
  164: 0x8c023ea8, 165: 0x8c023ee4, 166: 0x8c023f04, 167: 0x8c023f9c,
  168: 0x8c024038, 169: 0x8c02418c, 170: 0x8c0241aa, 171: 0x8c0241cc,
  172: 0x8c024060, 173: 0x8c0240c4, 174: 0x8c024158, 175: 0x8c0241f8,
  176: 0x8c024254, 177: 0x8c02427c, 178: 0x8c0242a8, 179: 0x8c0242d8,
  180: 0x8c02432c, 181: 0x8c024374, 182: 0x8c0243cc, 183: 0x8c024428,
  184: 0x8c024458, 185: 0x8c0244a8, 186: 0x8c02450c, 187: 0x8c024550,
  188: 0x8c0245c4, 189: 0x8c0245ee, 190: 0x8c02463c, 191: 0x8c024694,
  192: 0x8c0246bc, 193: 0x8c024744, 194: 0x8c024788, 195: 0x8c0247b0,
  196: 0x8c0247ec, 197: 0x8c024814, 198: 0x8c024878, 199: 0x8c0248b0,
  200: 0x8c0248e4, 201: 0x8c024928, 202: 0x8c024948, 203: 0x8c0249c0,
  204: 0x8c024a08, 205: 0x8c024a3c, 206: 0x8c024ad8, 207: 0x8c024b58,
  208: 0x8c024bdc, 209: 0x8c024bfa, 210: 0x8c024c1c, 211: 0x8c024c70,
  212: 0x8c024c8a, 213: 0x8c024cd0, 214: 0x8c024cb0, 215: 0x8c024d00,
  216: 0x8c024d28, 217: 0x8c024d88, 218: 0x8c024e30, 219: 0x8c024de8,
  220: 0x8c024ea4, 221: 0x8c024f18, 222: 0x8c024fe8, 223: 0x8c024f8c,
  224: 0x8c024fb4, 225: 0x8c02500c, 226: 0x8c02503c, 227: 0x8c0250b0,
  228: 0x8c0250ce, 229: 0x8c025f66, 230: 0x8c025f94, 231: 0x8c025fac,
  232: 0x8c025fdc, 233: 0x8c026018, 234: 0x8c026048, 235: 0x8c0260b4,
  236: 0x8c0260d2, 237: 0x8c0260f4, 238: 0x8c0250f8, 239: 0x8c02512c,
  240: 0x8c0251ac, 241: 0x8c025f48, 242: 0x8c025230, 243: 0x8c02525c,
  244: 0x8c025288, 245: 0x8c025320, 246: 0x8c02533c, 247: 0x8c0253c0,
  248: 0x8c02559c, 249: 0x8c02573c, 250: 0x8c025850, 251: 0x8c025a56,
  252: 0x8c025b20, 253: 0x8c025bac, 254: 0x8c025c40, 255: 0x8c025c80,
  256: 0x8c025cc0, 257: 0x8c025d0c, 258: 0x8c025d1e, 259: 0x8c025448,
  260: 0x8c025484, 261: 0x8c0254e4, 262: 0x8c025d34, 263: 0x8c025d60,
  264: 0x8c025d7c, 265: 0x8c025dac, 266: 0x8c025dc4, 267: 0x8c025de8,
  268: 0x8c025e14, 269: 0x8c025e34, 270: 0x8c025eec, 271: 0x8c026154,
  272: 0x8c02616c, 273: 0x8c0261a8, 274: 0x8c0261e4, 275: 0x8c026218,
  276: 0x8c026248, 277: 0x8c026270, 278: 0x8c0262ac, 279: 0x8c0269c8,
  280: 0x8c0269e8, 281: 0x8c026a3c, 282: 0x8c0262c4, 283: 0x8c026358,
  284: 0x8c026370, 285: 0x8c026430, 286: 0x8c026510, 287: 0x8c0263c8,
  288: 0x8c026488, 289: 0x8c026568, 290: 0x8c026734, 291: 0x8c02678c,
  292: 0x8c0267a4, 293: 0x8c0267f0, 294: 0x8c026820, 295: 0x8c0266ac,
  296: 0x8c026850, 297: 0x8c026874, 298: 0x8c0268f0, 299: 0x8c026584,
  300: 0x8c0265c4, 301: 0x8c0265dc, 302: 0x8c026614, 303: 0x8c026644,
  304: 0x8c026668, 305: 0x8c026914, 306: 0x8c02696c, 307: 0x8c026a5c,
  308: 0x8c026ac0, 309: 0x8c026af4, 310: 0x8c026b30, 311: 0x8c026b64,
  312: 0x8c026ba0, 313: 0x8c026bdc, 314: 0x8c026c0c, 315: 0x8c026c3c,
  316: 0x8c026c70, 317: 0x8c026c98, 318: 0x8c026cc0, 319: 0x8c026cf4,
  320: 0x8c026d7e, 321: 0x8c026db4, 322: 0x8c026de8, 323: 0x8c026e2c,
  324: 0x8c026e64, 325: 0x8c026e6e, 326: 0x8c026ea0, 327: 0x8c027094,
  328: 0x8c0270c8, 329: 0x8c0270f0, 330: 0x8c029654, 331: 0x8c0296c8,
  332: 0x8c029f78, 333: 0x8c027160, 334: 0x8c02717e, 335: 0x8c027190,
  336: 0x8c02719a, 337: 0x8c0271b4, 338: 0x8c026eb8, 339: 0x8c026f04,
  340: 0x8c026f50, 341: 0x8c026f8c, 342: 0x8c026fc8, 343: 0x8c026ffc,
  344: 0x8c027030, 345: 0x8c027060, 346: 0x8c0271fc, 347: 0x8c027248,
  348: 0x8c0271e4, 349: 0x8c02727c, 350: 0x8c0272d0, 351: 0x8c0272f4,
  352: 0x8c027324, 353: 0x8c0273b4, 354: 0x8c0273dc, 355: 0x8c027422,
  356: 0x8c027444, 357: 0x8c027462, 358: 0x8c02abbc, 359: 0x8c027380,
  360: 0x8c0274e0, 361: 0x8c0274b8, 362: 0x8c027404, 363: 0x8c027508,
  364: 0x8c02753c, 365: 0x8c027498, 366: 0x8c027570, 367: 0x8c0275a4,
  368: 0x8c0275d8, 369: 0x8c027818, 370: 0x8c027678, 371: 0x8c027718,
  372: 0x8c027798, 373: 0x8c02785e, 374: 0x8c02787c, 375: 0x8c027840,
  376: 0x8c027894, 377: 0x8c02790c, 378: 0x8c0290f4, 379: 0x8c029124,
  380: 0x8c0291ba, 381: 0x8c0291f0, 382: 0x8c029208, 383: 0x8c029224,
  384: 0x8c02924c, 385: 0x8c027954, 386: 0x8c027970, 387: 0x8c0279a4,
  388: 0x8c0279ba, 389: 0x8c0279d8, 390: 0x8c027a0c, 391: 0x8c027a3c,
  392: 0x8c027a78, 393: 0x8c027aa0, 394: 0x8c027abe, 395: 0x8c027ae0,
  396: 0x8c027af4, 397: 0x8c027b54, 398: 0x8c027b70, 399: 0x8c027b8c,
  400: 0x8c027bac, 401: 0x8c027bd0, 402: 0x8c027c18, 403: 0x8c027c2c,
  404: 0x8c027c54, 405: 0x8c027c88, 406: 0x8c027cc0, 407: 0x8c027ce8,
  408: 0x8c027d10, 409: 0x8c027d8c, 410: 0x8c027df4, 411: 0x8c027e34,
  412: 0x8c027e74, 413: 0x8c027e8c, 414: 0x8c027ebc, 415: 0x8c027eda,
  416: 0x8c027efc, 417: 0x8c027f24, 418: 0x8c027f4c, 419: 0x8c027f74,
  420: 0x8c027f9c, 421: 0x8c027ff0, 422: 0x8c028050, 423: 0x8c0280ac,
  424: 0x8c0280d4, 425: 0x8c028104, 426: 0x8c028138, 427: 0x8c028160,
  428: 0x8c028188, 429: 0x8c0281c0, 430: 0x8c028218, 431: 0x8c028258,
  432: 0x8c02826c, 433: 0x8c028298, 434: 0x8c0282c0, 435: 0x8c0282e8,
  436: 0x8c028306, 437: 0x8c028328, 438: 0x8c028332, 439: 0x8c028504,
  440: 0x8c02854c, 441: 0x8c02857c, 442: 0x8c0285b8, 443: 0x8c028600,
  444: 0x8c02861e, 445: 0x8c028640, 446: 0x8c028654, 447: 0x8c028670,
  448: 0x8c028684, 449: 0x8c0286ac, 450: 0x8c0286e8, 451: 0x8c028760,
  452: 0x8c028774, 453: 0x8c028790, 454: 0x8c0287b0, 455: 0x8c0287d0,
  456: 0x8c0287ee, 457: 0x8c028818, 458: 0x8c028834, 459: 0x8c028854,
  460: 0x8c028868, 461: 0x8c028884, 462: 0x8c0288a8, 463: 0x8c028924,
  464: 0x8c02894c, 465: 0x8c0289c0, 466: 0x8c0289e8, 467: 0x8c028a18,
  468: 0x8c028a48, 469: 0x8c028358, 470: 0x8c028370, 471: 0x8c0283ac,
  472: 0x8c0283c4, 473: 0x8c028418, 474: 0x8c028430, 475: 0x8c028480,
  476: 0x8c028494, 477: 0x8c0284b0, 478: 0x8c0284ec, 479: 0x8c028a78,
  480: 0x8c028afc, 481: 0x8c028b80, 482: 0x8c028be0, 483: 0x8c028c40,
  484: 0x8c028da8, 485: 0x8c028db2, 486: 0x8c028c64, 487: 0x8c028c98,
  488: 0x8c028cf8, 489: 0x8c028d3c, 490: 0x8c028d52, 491: 0x8c028d70,
  492: 0x8c028d8c, 493: 0x8c028dec, 494: 0x8c028df6, 495: 0x8c028e54,
  496: 0x8c028e76, 497: 0x8c028f54, 498: 0x8c028f88, 499: 0x8c028ed8,
  500: 0x8c028e94, 501: 0x8c028efc, 502: 0x8c028f30, 503: 0x8c028fa8,
  504: 0x8c028fd8, 505: 0x8c029000, 506: 0x8c029028, 507: 0x8c029288,
  508: 0x8c0292cc, 509: 0x8c029308, 510: 0x8c02935c, 511: 0x8c0293ac,
  512: 0x8c0293c4, 513: 0x8c02942c, 514: 0x8c02943c, 515: 0x8c029468,
  516: 0x8c029490, 517: 0x8c029508, 518: 0x8c029564, 519: 0x8c0295a0,
  520: 0x8c0295ec, 521: 0x8c029608, 522: 0x8c02963c, 523: 0x8c0296f4,
  524: 0x8c029724, 525: 0x8c029798, 526: 0x8c0297f8, 527: 0x8c02982c,
  528: 0x8c029860, 529: 0x8c029894, 530: 0x8c0298c4, 531: 0x8c0298d8,
  532: 0x8c029900, 533: 0x8c02991c, 534: 0x8c02994c, 535: 0x8c029964,
  536: 0x8c029984, 537: 0x8c0299c0, 538: 0x8c0299d8, 539: 0x8c029a14,
  540: 0x8c029a3c, 541: 0x8c029a64, 542: 0x8c029a8c, 543: 0x8c029aaa,
  544: 0x8c029acc, 545: 0x8c029af2, 546: 0x8c029b18, 547: 0x8c029b78,
  548: 0x8c029bbc, 549: 0x8c029bd0, 550: 0x8c029bec, 551: 0x8c029c04,
  552: 0x8c029c34, 553: 0x8c029d60, 554: 0x8c029d90, 555: 0x8c029df4,
  556: 0x8c029e24, 557: 0x8c029e98, 558: 0x8c029e54, 559: 0x8c029f00,
  560: 0x8c029f1e, 561: 0x8c029f40, 562: 0x8c029f54, 563: 0x8c029f98,
  564: 0x8c029fdc, 565: 0x8c029ff4, 566: 0x8c02a074, 567: 0x8c02a0b0,
  568: 0x8c02a0d8, 569: 0x8c02a108, 570: 0x8c02a144, 571: 0x8c02a174,
  572: 0x8c02a1a4, 573: 0x8c02a1cc, 574: 0x8c02a1fc, 575: 0x8c02a5c0,
  576: 0x8c02a25c, 577: 0x8c02a284, 578: 0x8c02a2ac, 579: 0x8c02a304,
  580: 0x8c02a35c, 581: 0x8c02a37c, 582: 0x8c02a3cc, 583: 0x8c02a3e0,
  584: 0x8c02a408, 585: 0x8c02a430, 586: 0x8c02a4c8, 587: 0x8c02a52c,
  588: 0x8c02a558, 589: 0x8c02a828, 590: 0x8c02a864, 591: 0x8c02a8a0,
  592: 0x8c02a8ec, 593: 0x8c02a90a, 594: 0x8c02a92c, 595: 0x8c02a944,
  596: 0x8c02a974, 597: 0x8c02a9ec, 598: 0x8c02aa38, 599: 0x8c02aa54,
  600: 0x8c02ab18, 601: 0x8c02ab2c, 602: 0x8c02ab54, 603: 0x8c02ab68,
  604: 0x8c02aa7c, 605: 0x8c02aab0, 606: 0x8c02aae4, 607: 0x8c02ac14,
  608: 0x8c02ac64, 609: 0x8c02abd4, 610: 0x8c02ac88, 611: 0x8c02acb8,
  612: 0x8c02ace0, 613: 0x8c02ad24, 614: 0x8c02af00, 615: 0x8c02af5c,
  616: 0x8c02af7c, 617: 0x8c02b030, 618: 0x8c02b046,
}


# ---------------------------------------------------------------------------
# AHF archive reader
# ---------------------------------------------------------------------------

def read_ahf(path):
    """Return (data, entries) from an AHF archive, or None if not an AHF."""
    data = open(path, 'rb').read()
    if data[:4] != b'AHFF':
        return None
    count = struct.unpack_from('<I', data, 8)[0]
    off = 16
    entries = []
    for _ in range(count):
        o, s = struct.unpack_from('<II', data, off)
        end = data.index(b'\x00', off + 12)
        name = data[off + 12:end].decode('latin1', errors='replace')
        entries.append({'path': name, 'offset': o, 'size': s})
        off += (end + 1 - off + 3) & ~3
    return data, entries


def ahf_get(ahf_data, entry):
    o, s = entry['offset'], entry['size']
    return ahf_data[o:o + s]


# ---------------------------------------------------------------------------
# ASB parser
# ---------------------------------------------------------------------------

class ASBScript:
    def __init__(self, data, name='?'):
        self.name = name
        self.raw = data
        self.ok = False
        self.magic = 0
        self.instr_count = 0
        self.data1_size = 0
        self.data2_size = 0
        self.jumptable_count = 0
        self.instructions = []   # list of (opcode, operand)
        self.data1 = b''
        self.data2 = b''
        self.jumptable = []      # list of (event_type, instr_index), see FUN_8c0ce44c
        self.data_section = b''  # data1 + data2, kept for the hex dump / string scan
        self.strings = []        # null-term strings found in data1+data2
        self._parse()

    def _parse(self):
        # Real sequential file layout, ground-truthed against FUN_8c0ce51a
        # (the actual DC loader) and byte-exact-validated against all 297
        # real .ASB files in the corpus (zero leftover bytes on every one):
        #   u32 magic; u32 instr_count; [instr_count x {u32 op, u32 arg}];
        #   u32 data1_size; [data1_size bytes];
        #   u32 data2_size; [data2_size bytes];
        #   u8  jumptable_count; [jumptable_count x {u32 event_type, u32 instr_index}]
        # NOTE: an earlier version of this parser treated data1_size/
        # data2_size as part of a fixed 16-byte header read up front
        # (before the instructions) -- that shifted the instruction stream
        # by exactly one 8-byte instruction (dropping real instruction 0
        # and reading past the real end into data1_size's own bytes as a
        # bogus trailing instruction). Flat "does CALL_API X ever appear"
        # scans were mostly unaffected (only instruction 0 of every script
        # was invisible), but per-instruction-index work (jump tables,
        # event->handler mapping) was not usable at all under the old model.
        d = self.raw
        pos = 0
        if len(d) < 8:
            return
        self.magic, self.instr_count = struct.unpack_from('<2I', d, pos)
        pos += 8
        if self.magic != ASB_MAGIC:
            return
        for i in range(self.instr_count):
            if pos + 8 > len(d):
                return
            op, arg = struct.unpack_from('<II', d, pos)
            self.instructions.append((op, arg))
            pos += 8
        if pos + 4 > len(d):
            return
        self.data1_size, = struct.unpack_from('<I', d, pos)
        pos += 4
        self.data1 = d[pos:pos + self.data1_size]
        pos += self.data1_size
        if pos + 4 > len(d):
            return
        self.data2_size, = struct.unpack_from('<I', d, pos)
        pos += 4
        self.data2 = d[pos:pos + self.data2_size]
        pos += self.data2_size
        if pos + 1 > len(d):
            return
        self.jumptable_count = d[pos]
        pos += 1
        for i in range(self.jumptable_count):
            if pos + 8 > len(d):
                break
            event_type, instr_index = struct.unpack_from('<II', d, pos)
            self.jumptable.append((event_type, instr_index))
            pos += 8
        self.ok = True
        self.data_section = self.data1 + self.data2
        self._extract_strings()

    def _extract_strings(self):
        ds = self.data_section
        pos = 0
        while pos < len(ds):
            if 32 <= ds[pos] < 127:
                end = pos
                while end < len(ds) and ds[end] != 0:
                    end += 1
                s = ds[pos:end].decode('latin1', errors='replace')
                if len(s) >= 3:
                    self.strings.append((pos, s))
                pos = end + 1
            else:
                pos += 1


def mnemonic(op):
    m = MNEMONICS.get(op)
    return m if m else f'op_{op:02X}'


def format_operand(op, arg):
    if arg == 0 and op in ZERO_ARG_OPS:
        return ''
    if op in FLOAT_OPERAND_OPS:
        try:
            fval = struct.unpack('<f', struct.pack('<I', arg))[0]
            return f'0x{arg:08x}  ; {fval:.6g}'
        except Exception:
            pass
    if op == 0x07:  # CALL_API — show function address
        addr = API_TABLE.get(arg)
        if addr is not None:
            return f'{arg}  ; FUN_{addr:08x}'
        return f'{arg}  ; (out of range)'
    if op in JUMP_OPS:
        return f'{arg}  ; → instr {arg - 1}'  # operand is 1-based; 0-based target = arg-1
    return f'0x{arg:08x}  ; {arg}'


# ---------------------------------------------------------------------------
# Output formatters
# ---------------------------------------------------------------------------

def print_header(s):
    print(f"; script: {s.name}")
    print(f"; size:   {len(s.raw)} bytes")
    print(f"; magic:  0x{s.magic:04x}   instr_count: {s.instr_count}"
          f"   data1_size: {s.data1_size}   data2_size: {s.data2_size}"
          f"   jumptable_count: {s.jumptable_count}")
    if s.jumptable:
        print(f"; jump table ({len(s.jumptable)} entries, event_type -> instr_index):")
        for event_type, instr_index in s.jumptable:
            print(f";   event {event_type:3d} (0x{event_type:x})  -> instr {instr_index}")
    if s.strings:
        print(f"; strings in data section ({len(s.strings)}):")
        print(f";   [combined]  [operand]   -- 'operand' is what ADDR_A/ADDR_B "
              f"actually push (see header docs)")
        for off, st in s.strings:
            if off >= s.data1_size:
                who = f"d2+{off - s.data1_size:<6}"   # matches an ADDR_B operand
            else:
                who = f"d1+{off:<6}"                  # matches an ADDR_A operand
            print(f";   +{off:#06x}  {who}: {st!r}")


def print_disasm(s, show_data=True):
    print_header(s)
    print()
    for i, (op, arg) in enumerate(s.instructions):
        mn = mnemonic(op)
        oper = format_operand(op, arg)
        print(f"  {i:5d}  {mn:<14} {oper}")
    if show_data and s.data_section:
        print()
        print(f"; data section ({len(s.data_section)} bytes):")
        ds = s.data_section
        for row in range(0, len(ds), 16):
            chunk = ds[row:row + 16]
            hex_s = ' '.join(f'{b:02x}' for b in chunk)
            asc_s = ''.join(chr(b) if 32 <= b < 127 else '.' for b in chunk)
            print(f";  {row:04x}: {hex_s:<48}  {asc_s}")


def print_stats(scripts):
    freq = Counter()
    operand_samples = {}
    for s in scripts:
        for op, arg in s.instructions:
            freq[op] += 1
            operand_samples.setdefault(op, [])
            if len(operand_samples[op]) < 6:
                operand_samples[op].append(arg)

    print(f"{'Op':>4}  {'Name':<14}  {'Count':>8}  Operand samples")
    print('-' * 70)
    for op, cnt in sorted(freq.items(), key=lambda x: -x[1]):
        mn = mnemonic(op)
        samps = ', '.join(
            (f'{a}' if a < 0x1000 else f'0x{a:x}')
            for a in operand_samples.get(op, [])[:5]
        )
        print(f" 0x{op:02x}  {mn:<14}  {cnt:8d}  {samps}")


def to_json(s):
    return {
        'name': s.name,
        'size': len(s.raw),
        'magic': s.magic,
        'instr_count': s.instr_count,
        'data1_size': s.data1_size,
        'data2_size': s.data2_size,
        'jumptable_count': s.jumptable_count,
        'instructions': [{'op': op, 'arg': arg} for op, arg in s.instructions],
        'jumptable': [{'event_type': ev, 'instr_index': idx} for ev, idx in s.jumptable],
        # 'offset' is combined (data1+data2); 'section'/'operand' give the value
        # an ADDR_A/ADDR_B instruction would actually carry -- use those to
        # resolve operands, never 'offset' (see the ADDR_A/ADDR_B header docs).
        'strings': [{'offset': off, 'value': st,
                     'section': 2 if off >= s.data1_size else 1,
                     'operand': off - s.data1_size if off >= s.data1_size else off}
                    for off, st in s.strings],
    }


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main():
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 0

    flags = {a for a in args if a.startswith('--')}
    positional = [a for a in args if not a.startswith('--')]

    show_data   = '--no-data'   not in flags
    show_disasm = '--no-disasm' not in flags
    do_all      = '--all'   in flags
    do_stats    = '--stats' in flags
    do_json     = '--json'  in flags

    if not positional:
        print("Error: no file specified.", file=sys.stderr)
        return 1

    first = positional[0]

    # --- Raw ASB file ---
    if first.upper().endswith('.ASB'):
        raw = open(first, 'rb').read()
        s = ASBScript(raw, name=os.path.basename(first))
        if not s.ok:
            print(f"Bad magic: 0x{s.magic:x}", file=sys.stderr)
            return 1
        if do_json:
            print(json.dumps(to_json(s), indent=2))
        else:
            print_disasm(s, show_data=show_data)
        return 0

    # --- AHF archive ---
    result = read_ahf(first)
    if result is None:
        print(f"{first}: not a valid AHF archive", file=sys.stderr)
        return 1
    ahf_data, entries = result

    asb_entries = [e for e in entries if e['path'].upper().endswith('.ASB') and e['size'] > 0]
    if not asb_entries:
        print("No ASB entries found in archive.")
        return 0

    # List mode (no extra args, no flags)
    if not do_all and not do_stats and not do_json and len(positional) == 1:
        print(f"ASB entries in {os.path.basename(first)} ({len(asb_entries)} scripts):")
        for e in asb_entries:
            s = ASBScript(ahf_get(ahf_data, e), name=e['path'])
            flag = 'OK' if s.ok else f'BAD_MAGIC(0x{s.magic:x})'
            print(f"  {e['size']:6d} B  ic={s.instr_count:4d}  jt={s.jumptable_count:3d}"
                  f"  [{flag}]  {e['path']}")
        return 0

    # Filter to a specific script by name
    if len(positional) == 2:
        needle = positional[1].replace('/', '\\').upper()
        asb_entries = [e for e in asb_entries
                       if e['path'].upper().endswith(needle)
                       or os.path.basename(e['path'].upper()) == needle]
        if not asb_entries:
            print(f"No ASB entry matching '{positional[1]}'", file=sys.stderr)
            return 1

    scripts = [ASBScript(ahf_get(ahf_data, e), name=e['path']) for e in asb_entries]

    if do_json:
        print(json.dumps([to_json(s) for s in scripts], indent=2))
        return 0

    if do_stats:
        print_stats(scripts)
        return 0

    # Disassemble
    for i, s in enumerate(scripts):
        if i > 0:
            print()
            print('=' * 70)
            print()
        if not s.ok:
            print(f"; ERROR: bad magic 0x{s.magic:x} in {s.name}", file=sys.stderr)
            continue
        if show_disasm:
            print_disasm(s, show_data=show_data)
        else:
            print_header(s)

    return 0


if __name__ == '__main__':
    sys.exit(main())
