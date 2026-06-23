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

ASB format (as reverse-engineered from Headhunter DC):
    u32  magic      = 0x0244  (constant across all 138 unique scripts)
    u32  instr_cnt  number of 8-byte instruction pairs that follow
    u32  unk2       often 35-36 (script "class"?); 0 for standalone scripts
    u32  unk3       often 0; 0x18 on 5060HZ.ASB (possible entry-point hint)
    [instr_cnt × { u32 opcode, u32 operand }]
    [data section: strings, jump tables, misc literals]

Known opcodes (educated guess from frequency + pattern analysis):
  0x00  PUSH_INT   push small integer constant (operand)
  0x01  PUSH_CONST push 32-bit literal (interpret as float or int)
  0x02  ?
  0x03  POP        discard top of stack (operand always 0)
  0x04  ?
  0x05  CALL_API   call game-engine API function #operand
  0x06  JMP_IF     conditional branch to instruction index operand
  0x07  CALL       call script/global function #operand
  0x08  ?
  0x09  ?
  0x0a  ?
  0x0b  ?
  0x0c  ?
  0x0d  ?
  0x0f  ?
  0x11  ?          zero operand, may be RETURN
  0x12  ?
  0x15  ?
  0x16  ?
  0x17  ?
  0x18  ?
  0x1a  ?
  0x1b  ?
  0x1c  ?
  0x1e  ?          zero operand, very frequent
  0x1f  ?
  0x20  ?
  0x22  LOAD_VAR   load local variable at byte-offset operand (mult of 4)
  0x23  STORE_VAR  store local variable at byte-offset operand (mult of 4)
  0x24  ?
"""

import struct, sys, os, json
from collections import Counter

ASB_MAGIC = 0x0244

# Opcode mnemonic table — unknown = None (printed as op_XX)
MNEMONICS = {
    0x00: 'PUSH_INT',
    0x01: 'PUSH_CONST',
    0x02: None,
    0x03: 'POP',
    0x04: None,
    0x05: 'CALL_API',
    0x06: 'JMP_IF',
    0x07: 'CALL',
    0x08: None,
    0x09: None,
    0x0a: None,
    0x0b: None,
    0x0c: None,
    0x0d: None,
    0x0f: None,
    0x11: None,
    0x12: None,
    0x15: None,
    0x16: None,
    0x17: None,
    0x18: None,
    0x1a: None,
    0x1b: None,
    0x1c: None,
    0x1e: None,
    0x1f: None,
    0x20: None,
    0x22: 'LOAD_VAR',
    0x23: 'STORE_VAR',
    0x24: None,
}

# Opcodes whose operand is a 32-bit float literal
FLOAT_OPERAND_OPS = {0x01}

# Opcodes whose operand is always 0 / meaningless (suppress hex display)
ZERO_ARG_OPS = {0x03, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0f,
                0x11, 0x12, 0x15, 0x16, 0x17, 0x18, 0x1a, 0x1b,
                0x1c, 0x1e, 0x1f, 0x20, 0x24}


# ---------------------------------------------------------------------------
# AHF archive reader
# ---------------------------------------------------------------------------

def read_ahf(path):
    """Return list of {path, offset, size} entries from an AHF archive."""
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
        self.unk2 = 0
        self.unk3 = 0
        self.instructions = []   # list of (opcode, operand)
        self.data_section = b''
        self.strings = []        # null-term strings found in data section
        self._parse()

    def _parse(self):
        d = self.raw
        if len(d) < 16:
            return
        self.magic, self.instr_count, self.unk2, self.unk3 = \
            struct.unpack_from('<4I', d, 0)
        if self.magic != ASB_MAGIC:
            return
        self.ok = True
        instrs_end = 16 + self.instr_count * 8
        for i in range(self.instr_count):
            base = 16 + i * 8
            if base + 8 > len(d):
                break
            op, arg = struct.unpack_from('<II', d, base)
            self.instructions.append((op, arg))
        self.data_section = d[instrs_end:] if instrs_end < len(d) else b''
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
    return f'0x{arg:08x}  ; {arg}'


# ---------------------------------------------------------------------------
# Output formatters
# ---------------------------------------------------------------------------

def print_header(s):
    print(f"; script: {s.name}")
    print(f"; size:   {len(s.raw)} bytes")
    print(f"; magic:  0x{s.magic:04x}   instr_count: {s.instr_count}"
          f"   unk2: {s.unk2}   unk3: {s.unk3}")
    if s.strings:
        print(f"; strings in data section ({len(s.strings)}):")
        for off, st in s.strings:
            print(f";   +{off:#06x}: {st!r}")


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
        'unk2': s.unk2,
        'unk3': s.unk3,
        'instructions': [{'op': op, 'arg': arg} for op, arg in s.instructions],
        'strings': [{'offset': off, 'value': st} for off, st in s.strings],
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

    show_data  = '--no-data'  not in flags
    show_disasm = '--no-disasm' not in flags
    do_all     = '--all'   in flags
    do_stats   = '--stats' in flags
    do_json    = '--json'  in flags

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
            print(f"  {e['size']:6d} B  ic={s.instr_count:4d}  unk2={s.unk2:3d}  unk3={s.unk3:3d}"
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
