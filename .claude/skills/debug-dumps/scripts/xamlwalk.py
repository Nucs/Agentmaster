"""Name a Windows.UI.Xaml element out of a FULL dump: its class, its parent chain, its subtree and their texts.

Why: a XAML fail-fast (0xC000027B) names a framework handler, never the element it ran for. The element is usually on
the fail-fast stack itself - CommonBrowserHost::CLR_FireEvent's pListener / pSender slots (SKILL.md section 5b gives
the steps). From that address this tool says WHICH element it is: each core object's class (its vtable, named through
diasym against Windows.UI.Xaml.pdb), its x:Name, and either the chain up to the root (where in the window it is) or the
subtree under it (the TextBlocks' texts usually identify the exact row or card). Verified 2026-12-05 on production's
crash: CGrid > CStackPanel > ScrollViewer > ... > Grid "ContentArea" > TerminalPage, the side panel's card list, and
the card's texts named the closed session.

Usage (from any folder; Python 3, standard library only; run with -I):
    python -I xamlwalk.py <dmp> <Windows.UI.Xaml.pdb> parents <element-hex> [max-depth=40]
    python -I xamlwalk.py <dmp> <Windows.UI.Xaml.pdb> subtree <element-hex> [max-depth=6]
  <dmp>     a FULL dump (the objects live in the heap; a minidump without private memory has none of them).
  <pdb>     the Windows.UI.Xaml.pdb matching the dump's Windows.UI.Xaml.dll (dumpstowed prints its symbol server URL
            and its symbol-cache path; Microsoft's public XAML PDBs carry the types this layout comes from).
  element   the address of a native core object (a CDependencyObject: CGrid, CTextBlock, ...), hex, no 0x needed.

The layout: CDependencyObject +0x00 vtable, +0x18 m_strName (xstring_ptr), +0x30 m_pDXAMLPeer (bit 0 a flag), +0x38
m_pParent; CUIElement +0x160 m_pChildren (a CUIElementCollection: CDOCollection::m_items, a std::vector, at +0x80);
CTextBlock +0x1E0 m_strText. Read with diatype ("udt CDependencyObject", "udt CUIElement", "udt CDOCollection",
"udt CTextBlock") from Windows.UI.Xaml.dll 10.0.26100.9818's PDB. A different XAML build may move them: check with
diatype before trusting a walk that reads garbage.
Exit code: 0, or 2 on a usage error / a dump without the XAML module.
"""
import struct
import subprocess
import sys
from pathlib import Path

MODULE_LIST_STREAM = 4
MEMORY64_LIST_STREAM = 9

# CDependencyObject / CUIElement / CDOCollection / CTextBlock member offsets (see the module docstring).
OFFSET_NAME = 0x18
OFFSET_PEER = 0x30
OFFSET_PARENT = 0x38
OFFSET_CHILDREN = 0x160
OFFSET_COLLECTION_ITEMS = 0x80
OFFSET_TEXTBLOCK_TEXT = 0x1E0

# The skill's DIA symbolizer, which names a vtable RVA as its class (its public-symbol lookup).
DIASYM = Path(__file__).with_name("diasym.exe")


class Dump:
    """A read-only view of a minidump: its captured memory (Memory64List) and its modules (ModuleList).

    The file stays open for the object's life; reads seek and read, so nothing is mapped and nothing is written.
    """

    def __init__(self, path):
        """Open a dump and index its memory ranges and modules.

        Args:
            path: the dump file.

        Raises:
            SystemExit: when the file is not a minidump, or has no Memory64List (not a full dump).
            OSError: when the file cannot be opened or read.
        """
        self.f = open(path, "rb")
        header = self.f.read(32)
        signature, _version, streams, directory_rva = struct.unpack_from("<IIII", header, 0)
        if signature != 0x504D444D:  # 'MDMP'
            raise SystemExit(f"{path}: not a minidump")
        self.ranges = []
        self.modules = []
        self.f.seek(directory_rva)
        directory = self.f.read(12 * streams)
        for i in range(streams):
            stream_type, _size, rva = struct.unpack_from("<III", directory, 12 * i)
            if stream_type == MEMORY64_LIST_STREAM:
                self.f.seek(rva)
                count, base_rva = struct.unpack("<QQ", self.f.read(16))
                entries = self.f.read(16 * count)
                offset = base_rva
                for j in range(count):
                    start, length = struct.unpack_from("<QQ", entries, 16 * j)
                    self.ranges.append((start, length, offset))
                    offset += length
            elif stream_type == MODULE_LIST_STREAM:
                self.f.seek(rva)
                (count,) = struct.unpack("<I", self.f.read(4))
                raw = self.f.read(108 * count)  # MINIDUMP_MODULE is 108 bytes, packed
                for j in range(count):
                    base, size = struct.unpack_from("<QI", raw, 108 * j)
                    (name_rva,) = struct.unpack_from("<I", raw, 108 * j + 20)
                    self.modules.append((base, size, self._string_at(name_rva)))
        self.ranges.sort()
        if not self.ranges:
            raise SystemExit(f"{path}: no Memory64List - not a full dump")

    def _string_at(self, rva):
        """Read a MINIDUMP_STRING (a byte length, then UTF-16 text) at a file offset, keeping the file position.

        Args:
            rva: the string's offset in the dump file.

        Returns:
            The text.

        Raises:
            OSError: when the file cannot be read.
        """
        here = self.f.tell()
        self.f.seek(rva)
        (length,) = struct.unpack("<I", self.f.read(4))
        text = self.f.read(length).decode("utf-16-le", "replace")
        self.f.seek(here)
        return text

    def module_base(self, leaf):
        """Find a loaded module by its file name.

        Args:
            leaf: the module's file name, e.g. "Windows.UI.Xaml.dll" (compared case-insensitively).

        Returns:
            (load address, size), or (None, None) when the dump lists no such module.
        """
        for base, size, name in self.modules:
            if name.replace("/", "\\").split("\\")[-1].lower() == leaf.lower():
                return base, size
        return None, None

    def read(self, address, size):
        """Copy bytes of the crashed process's memory out of the dump.

        Args:
            address: the virtual address.
            size: how many bytes; one captured range must hold them all (the objects read here are small).

        Returns:
            The bytes, or None when the dump did not capture them.

        Raises:
            OSError: when the file cannot be read.
        """
        lo, hi = 0, len(self.ranges)
        while lo < hi:
            mid = (lo + hi) // 2
            if self.ranges[mid][0] <= address:
                lo = mid + 1
            else:
                hi = mid
        if lo == 0:
            return None
        start, length, offset = self.ranges[lo - 1]
        if address + size > start + length:
            return None
        self.f.seek(offset + (address - start))
        return self.f.read(size)

    def qword(self, address):
        """Read one pointer-sized value.

        Args:
            address: the virtual address.

        Returns:
            The 8 bytes there as an unsigned number, or None when not captured.

        Raises:
            OSError: when the file cannot be read.
        """
        data = self.read(address, 8)
        return None if data is None else struct.unpack("<Q", data)[0]


def text_of(dump, encoded):
    """Decode an xstring_ptr's encoded storage (an element's x:Name, a TextBlock's Text).

    The encoded pointer is an xstring_ptr_storage* {Buffer: WCHAR*, Count: low 30 bits}, or, with bit 0 set, an HSTRING
    (its header keeps the length at +4 and the characters' pointer at +0x10).

    Args:
        dump: the Dump.
        encoded: the xstring_ptr's 8-byte value (None when it could not be read).

    Returns:
        The text; '' for the empty string; '?' when any part of it is not in the dump. At most 300 characters.

    Raises:
        OSError: when the file cannot be read.
    """
    if encoded is None:
        return "?"
    if encoded & 1:
        header = dump.read(encoded & ~1, 0x18)
        if header is None:
            return "?"
        length = struct.unpack_from("<I", header, 4)[0]
        chars = struct.unpack_from("<Q", header, 0x10)[0]
        data = dump.read(chars, 2 * min(length, 300))
        return "?" if data is None else data.decode("utf-16-le", "replace")
    storage = dump.read(encoded, 12)
    if storage is None:
        return "?"
    buffer, count = struct.unpack("<QI", storage)
    count &= (1 << 30) - 1
    if not buffer or not count:
        return ""
    data = dump.read(buffer, 2 * min(count, 300))
    return "?" if data is None else data.decode("utf-16-le", "replace")


def class_names(vtables, xaml_base, xaml_size, pdb):
    """Name vtable addresses as their classes ("CTextBlock", "ctl::ComObject<DirectUI::Grid>") in one diasym call.

    Args:
        vtables: vtable addresses (0 and addresses outside Windows.UI.Xaml.dll are skipped).
        xaml_base: Windows.UI.Xaml.dll's load address in the dump.
        xaml_size: its image size.
        pdb: the matching Windows.UI.Xaml.pdb.

    Returns:
        A dict vtable address -> class name; an address diasym could not name is left out.

    Raises:
        OSError: when diasym.exe (beside this script; build.bat builds it) cannot be started.
    """
    rvas = sorted({v - xaml_base for v in vtables if v and xaml_base <= v < xaml_base + xaml_size})
    names = {}
    if not rvas:
        return names
    out = subprocess.run([str(DIASYM), pdb] + [f"{r:X}" for r in rvas], capture_output=True, text=True).stdout
    current = None
    for line in out.splitlines():
        if line.startswith("=== RVA 0x"):
            current = int(line.split("0x")[1].split()[0], 16)
        elif line.startswith("Public") and current is not None:
            name = line.split(":", 1)[1].split("(offset")[0].strip()
            names[current + xaml_base] = name.replace("::`vftable'", "")
    return names


def children_of(dump, node):
    """List a core UIElement's children, from its children collection's item vector.

    Args:
        dump: the Dump.
        node: the element's core object address.

    Returns:
        The children's core object addresses (empty for a leaf, or when the collection is not in the dump).

    Raises:
        OSError: when the file cannot be read.
    """
    collection = dump.qword(node + OFFSET_CHILDREN)
    if not collection:
        return []
    begin = dump.qword(collection + OFFSET_COLLECTION_ITEMS)
    end = dump.qword(collection + OFFSET_COLLECTION_ITEMS + 8)
    if not begin or not end or end < begin or end - begin > 8 * 8192:
        return []
    raw = dump.read(begin, end - begin)
    return [] if raw is None else list(struct.unpack(f"<{(end - begin) // 8}Q", raw))


def describe(dump, node, names):
    """Describe one core object on one line: its class, address, x:Name, a TextBlock's text and its peer's class.

    Args:
        dump: the Dump.
        node: the core object's address.
        names: class_names' answer for the walk's vtables.

    Returns:
        The line (a class diasym could not name shows as its vtable address).

    Raises:
        OSError: when the file cannot be read.
    """
    vtable = dump.qword(node) or 0
    cls = names.get(vtable, f"vt=0x{vtable:X}")
    line = f"{cls} 0x{node:X}"
    name = text_of(dump, dump.qword(node + OFFSET_NAME))
    if name:
        line += f" name={name!r}"
    if cls == "CTextBlock":
        line += f" text={text_of(dump, dump.qword(node + OFFSET_TEXTBLOCK_TEXT))!r}"
    peer = (dump.qword(node + OFFSET_PEER) or 0) & ~1
    if peer:
        peer_class = names.get(dump.qword(peer) or 0)
        line += f" peer={peer_class or f'0x{peer:X}'}"
    return line


def main():
    """Run one walk (parents or subtree) and print it.

    Returns:
        0 when the walk ran; 2 on a usage error or a dump without Windows.UI.Xaml.dll.

    Raises:
        SystemExit: when the file is not a full minidump (from Dump).
        OSError: when the dump or diasym.exe cannot be read or started.
    """
    if len(sys.argv) < 5 or sys.argv[3] not in ("parents", "subtree"):
        print(__doc__)
        return 2
    dump = Dump(sys.argv[1])
    pdb = sys.argv[2]
    mode = sys.argv[3]
    start = int(sys.argv[4], 16)
    depth = int(sys.argv[5]) if len(sys.argv) > 5 else (40 if mode == "parents" else 6)
    xaml_base, xaml_size = dump.module_base("Windows.UI.Xaml.dll")
    if xaml_base is None:
        print("Windows.UI.Xaml.dll is not in the dump's module list")
        return 2
    nodes = []
    if mode == "parents":
        # Up through m_pParent; the visited set ends a (corrupt) cycle.
        seen = set()
        node = start
        while node and node not in seen and len(nodes) < depth:
            seen.add(node)
            nodes.append((len(nodes), node))
            node = dump.qword(node + OFFSET_PARENT)
    else:
        def visit(node, level):
            """Collect `node` and its descendants down to the depth limit, depth first.

            Args:
                node: the core object's address.
                level: its depth below the start.
            """
            nodes.append((level, node))
            if level < depth:
                for child in children_of(dump, node):
                    visit(child, level + 1)
        visit(start, 0)
    # Name every class in one diasym call: the objects' vtables and their peers' vtables.
    vtables = []
    for _, node in nodes:
        vtables.append(dump.qword(node) or 0)
        peer = (dump.qword(node + OFFSET_PEER) or 0) & ~1
        if peer:
            vtables.append(dump.qword(peer) or 0)
    names = class_names(vtables, xaml_base, xaml_size, pdb)
    for level, node in nodes:
        indent = f"{level:2}  " if mode == "parents" else "  " * level
        print(indent + describe(dump, node, names))
    return 0


if __name__ == "__main__":
    sys.exit(main())
