#!/usr/bin/env python3
"""Print the faulting address/module of a Windows minidump (crash triage helper)."""
import struct
import sys


def read_u32(data, off):
    return struct.unpack_from("<I", data, off)[0]


def read_u64(data, off):
    return struct.unpack_from("<Q", data, off)[0]


def read_utf16_string(data, rva):
    if rva == 0:
        return ""
    length = read_u32(data, rva)
    raw = data[rva + 4:rva + 4 + length]
    return raw.decode("utf-16-le", errors="replace")


def main(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"MDMP":
        print("not a minidump:", path)
        return 1
    nstreams = read_u32(data, 8)
    dir_rva = read_u32(data, 12)
    streams = {}
    for i in range(nstreams):
        off = dir_rva + i * 12
        stype = read_u32(data, off)
        size = read_u32(data, off + 4)
        rva = read_u32(data, off + 8)
        streams[stype] = (size, rva)

    modules = []
    if 4 in streams:
        _, rva = streams[4]
        count = read_u32(data, rva)
        off = rva + 4
        for _ in range(count):
            base = read_u64(data, off)
            size = read_u32(data, off + 8)
            name_rva = read_u32(data, off + 20)
            modules.append((base, size, read_utf16_string(data, name_rva)))
            off += 108

    def describe(addr):
        for base, size, name in modules:
            if base <= addr < base + size:
                return f"{name}+0x{addr - base:x}"
        return f"0x{addr:x} (no module)"

    if 6 in streams:
        _, rva = streams[6]
        tid = read_u32(data, rva)
        code = read_u32(data, rva + 8)
        flags = read_u32(data, rva + 12)
        addr = read_u64(data, rva + 24)
        nparam = read_u32(data, rva + 32)
        params = [read_u64(data, rva + 40 + i * 8) for i in range(min(nparam, 4))]
        print(f"exception thread={tid} code=0x{code:08x} flags=0x{flags:x}")
        print(f"fault address: {describe(addr)}")
        if params:
            print("params: " + " ".join(f"0x{p:x}" for p in params))
    else:
        print("no exception stream")

    # Walk the exception thread's stack words and map values inside modules.
    if 3 in streams and 6 in streams:
        ex_tid = read_u32(data, streams[6][1])
        _, trva = streams[3]
        count = read_u32(data, trva)
        threads = {}
        off = trva + 4
        for _ in range(count):
            tid = read_u32(data, off)
            stack_start = read_u64(data, off + 24)
            stack_size = read_u32(data, off + 32)
            stack_rva = read_u32(data, off + 36)
            ctx_rva = read_u32(data, off + 44)
            threads[tid] = (stack_start, stack_size, stack_rva, ctx_rva)
            off += 48
        ex_rva = streams[6][1]
        if ex_tid in threads:
            stack_start, stack_size, stack_rva, ctx_rva = threads[ex_tid]
            ex_ctx_rva = read_u32(data, ex_rva + 164)
            if ex_ctx_rva != 0:
                ctx_rva = ex_ctx_rva
            rsp = read_u64(data, ctx_rva + 0x98)
            rip = read_u64(data, ctx_rva + 0xF8)
            print(f"exception thread rip=0x{rip:x} rsp=0x{rsp:x} (stack {stack_start:#x}+{stack_size:#x})")
            mem = data[stack_rva:stack_rva + stack_size] if stack_rva != 0 else None
            if mem is None:
                # Fall back to memory list streams.
                for stype in (5, 9):
                    if stype == 5 and stype in streams:
                        _, mrva = streams[5]
                        n = read_u32(data, mrva)
                        moff = mrva + 4
                        for _ in range(n):
                            start = read_u64(data, moff)
                            size = read_u32(data, moff + 8)
                            rva = read_u32(data, moff + 12)
                            if start <= rsp < start + size and rva != 0:
                                mem = data[rva:rva + size]
                                stack_start = start
                                break
                            moff += 16
                    if stype == 9 and stype in streams and mem is None:
                        _, mrva = streams[9]
                        n = read_u64(data, mrva)
                        moff = mrva + 8
                        for _ in range(n):
                            start = read_u64(data, moff)
                            size = read_u64(data, moff + 8)
                            rva = read_u64(data, moff + 16)
                            if start <= rsp < start + size:
                                mem = data[rva:rva + size]
                                stack_start = start
                                break
                            moff += 16
            if mem is not None:
                base_off = rsp - stack_start
                shown = 0
                for i in range(0, 0x300, 8):
                    pos = base_off + i
                    if pos + 8 > len(mem):
                        break
                    val = struct.unpack_from("<Q", mem, pos)[0]
                    for base, size, name in modules:
                        if base <= val < base + size:
                            print(f"  [rsp+0x{i:03x}] {describe(val)}")
                            shown += 1
                            break
                    if shown >= 24:
                        break
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "build/crash/latest.dmp"))
