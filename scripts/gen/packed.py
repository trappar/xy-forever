"""Tables the image holds deflated (font_tables.py, menu_shapes.py; unpacked by target/ui/assets.ipp)."""

import zlib

# Addresses otp_audit.py refuses in the image's data, its module's taken whole (functions move with every change).
REFUSED = ((0x04000000, 0x04000200), (0x8AB00000, 0x8AB88000))


def looks_like_address(data):
    words = (int.from_bytes(data[at : at + 4], 'little') for at in range(len(data) - 3))
    return any(low <= word < high for word in words for low, high in REFUSED)


def pack(raw):
    """raw as one raw deflate stream without a refused address at any place. Another zlib may give other bytes, so a test
    compares what is in them."""
    for memory in range(9, 0, -1):
        deflate = zlib.compressobj(9, zlib.DEFLATED, -15, memory)
        packed = deflate.compress(raw) + deflate.flush()
        if not looks_like_address(packed):
            return packed
    raise ValueError('every stream holds a refused address')


def unpack(packed):
    inflate = zlib.decompressobj(-15)
    raw = inflate.decompress(packed)
    assert inflate.eof and not inflate.unused_data
    return raw
