#!/usr/bin/env python3
"""
Build a binary AndroidManifest.xml (AXML format) for a simple SDL3 game.
This bypasses the need for aapt/aapt2 entirely.
"""
import struct
import sys

# Android binary XML chunk types
CHUNK_AXML     = 0x0003
CHUNK_STRING   = 0x0001
CHUNK_RESOURCEID = 0x0180
CHUNK_START_NS = 0x0100
CHUNK_END_NS   = 0x0101
CHUNK_START_TAG = 0x0102
CHUNK_END_TAG  = 0x0103

# Android resource IDs for common manifest attributes
ATTR_IDS = {
    'versionCode': 0x0101021b,
    'versionName': 0x0101021c,
    'installLocation': 0x01010292,
    'minSdkVersion': 0x0101020c,
    'targetSdkVersion': 0x01010270,
    'label': 0x01010001,
    'name': 0x01010003,
    'theme': 0x01010000,
    'hardwareAccelerated': 0x010102d3,
    'allowBackup': 0x01010280,
    'screenOrientation': 0x0101001e,
    'configChanges': 0x0101001f,
    'launchMode': 0x0101001d,
    'exported': 0x01010010,
    'alwaysRetainTaskState': 0x01010203,
    'glEsVersion': 0x01020000,
    'required': 0x0101028e,
    'package': 0x01010000,  # not actually used as resource attr
}

# Value types
TYPE_STRING = 0x03
TYPE_INT    = 0x10
TYPE_BOOL   = 0x12
TYPE_REFERENCE = 0x01

class AXMLWriter:
    def __init__(self):
        self.strings = []
        self.string_map = {}
        self.res_ids = []
        self.body = bytearray()
        self.ns_uri_idx = -1
        self.ns_prefix_idx = -1
        self.line = 1

    def add_string(self, s):
        if s in self.string_map:
            return self.string_map[s]
        idx = len(self.strings)
        self.strings.append(s)
        self.string_map[s] = idx
        return idx

    def _write_chunk(self, chunk_type, data):
        size = 8 + len(data)
        self.body += struct.pack('<HHI', chunk_type, 8, size)
        self.body += data

    def start_namespace(self, prefix, uri):
        self.ns_prefix_idx = self.add_string(prefix)
        self.ns_uri_idx = self.add_string(uri)
        data = struct.pack('<IIIII',
            self.line, 0xFFFFFFFF,
            self.ns_prefix_idx, self.ns_uri_idx,
            0xFFFFFFFF)  # padding? not needed
        # Actually the format is: line, comment, prefix, uri
        data = struct.pack('<IIII',
            self.line, 0xFFFFFFFF,
            self.ns_prefix_idx, self.ns_uri_idx)
        chunk = struct.pack('<HHI', CHUNK_START_NS, 16, 16 + len(data)) + data
        self.body += chunk

    def end_namespace(self):
        data = struct.pack('<IIII',
            self.line, 0xFFFFFFFF,
            self.ns_prefix_idx, self.ns_uri_idx)
        chunk = struct.pack('<HHI', CHUNK_END_NS, 16, 16 + len(data)) + data
        self.body += chunk

    def start_tag(self, ns, name, attrs=None):
        """attrs: list of (ns_uri, name, value_str, type, value)"""
        if attrs is None:
            attrs = []

        ns_idx = self.add_string(ns) if ns else 0xFFFFFFFF
        name_idx = self.add_string(name)

        attr_data = bytearray()
        for a_ns, a_name, a_raw, a_type, a_val in attrs:
            a_ns_idx = self.add_string(a_ns) if a_ns else 0xFFFFFFFF
            a_name_idx = self.add_string(a_name)
            a_raw_idx = self.add_string(a_raw) if a_raw is not None and a_type == TYPE_STRING else 0xFFFFFFFF

            # attr entry: ns, name, rawValue, size(4)+0(1)+type(1)+data(4)
            attr_data += struct.pack('<III', a_ns_idx, a_name_idx, a_raw_idx)
            attr_data += struct.pack('<HBB I', 8, 0, a_type, a_val if a_type != TYPE_STRING else a_raw_idx)

        attr_count = len(attrs)
        # header: line, comment, ns, name, attrStart(14), attrSize(14), attrCount, idIndex, classIndex, styleIndex
        header = struct.pack('<IIII HH HHHH',
            self.line, 0xFFFFFFFF, ns_idx, name_idx,
            0x0014, 0x0014,  # attrStart, attrSize
            attr_count, 0, 0, 0)

        total_size = 16 + len(header) + len(attr_data)
        chunk = struct.pack('<HHI', CHUNK_START_TAG, 16, total_size) + header + attr_data
        self.body += chunk
        self.line += 1

    def end_tag(self, ns, name):
        ns_idx = self.add_string(ns) if ns else 0xFFFFFFFF
        name_idx = self.add_string(name)

        data = struct.pack('<IIII',
            self.line, 0xFFFFFFFF, ns_idx, name_idx)
        chunk = struct.pack('<HHI', CHUNK_END_TAG, 16, 16 + len(data)) + data
        self.body += chunk
        self.line += 1

    def build_string_pool(self):
        """Build the string pool chunk"""
        n = len(self.strings)
        # Encode strings as UTF-16LE
        encoded = []
        for s in self.strings:
            u16 = s.encode('utf-16-le')
            # format: uint16 char_len, uint16 byte_len(?), chars, null terminator
            encoded.append(struct.pack('<HH', len(s), len(s)) + u16 + b'\x00\x00')

        # Calculate offsets
        str_data = bytearray()
        offsets = []
        for e in encoded:
            offsets.append(len(str_data))
            str_data += e

        # String pool header
        # type, headerSize, chunkSize, stringCount, styleCount, flags, stringsStart, stylesStart
        flags = 0  # UTF-16
        header_size = 28
        offsets_size = n * 4
        strings_start = header_size + offsets_size
        chunk_size = strings_start + len(str_data)

        pool = struct.pack('<HHI IIII I',
            CHUNK_STRING, header_size, chunk_size,
            n, 0, flags, strings_start, 0)

        for o in offsets:
            pool += struct.pack('<I', o)

        pool += bytes(str_data)
        return pool

    def build_resource_ids(self):
        """Build resource ID chunk mapping string indices to resource IDs"""
        if not self.res_ids:
            return b''
        data = bytearray()
        for rid in self.res_ids:
            data += struct.pack('<I', rid)
        chunk_size = 8 + len(data)
        return struct.pack('<HHI', CHUNK_RESOURCEID, 8, chunk_size) + data

    def build(self):
        string_pool = self.build_string_pool()
        res_ids = self.build_resource_ids()
        content = string_pool + res_ids + bytes(self.body)
        # AXML header
        header = struct.pack('<HHI', CHUNK_AXML, 8, 8 + len(content))
        return header + content


def build_manifest():
    w = AXMLWriter()

    NS = "http://schemas.android.com/apk/res/android"

    w.start_namespace("android", NS)

    w.start_tag(None, "manifest", [
        (None, "package", "com.artillery.game", TYPE_STRING, 0),
        (NS, "versionCode", None, TYPE_INT, 1),
        (NS, "versionName", "1.0", TYPE_STRING, 0),
        (NS, "installLocation", None, TYPE_INT, 0),  # auto
    ])

    # uses-sdk
    w.start_tag(None, "uses-sdk", [
        (NS, "minSdkVersion", None, TYPE_INT, 26),
        (NS, "targetSdkVersion", None, TYPE_INT, 35),
    ])
    w.end_tag(None, "uses-sdk")

    # uses-feature GL ES 2.0
    w.start_tag(None, "uses-feature", [
        (NS, "glEsVersion", None, TYPE_INT, 0x00020000),
    ])
    w.end_tag(None, "uses-feature")

    # application
    w.start_tag(None, "application", [
        (NS, "label", "Artillery", TYPE_STRING, 0),
        (NS, "hardwareAccelerated", None, TYPE_BOOL, 0xFFFFFFFF),  # true
    ])

    # activity
    config_changes = (
        0x00000004 |  # locale
        0x00000080 |  # orientation
        0x00000200 |  # screenLayout
        0x00000400 |  # screenSize
        0x00000800 |  # smallestScreenSize
        0x00001000 |  # uiMode
        0x00000010 |  # keyboard
        0x00000020 |  # keyboardHidden
        0x00000040    # navigation
    )

    w.start_tag(None, "activity", [
        (NS, "name", "org.libsdl.app.SDLActivity", TYPE_STRING, 0),
        (NS, "label", "Artillery", TYPE_STRING, 0),
        (NS, "screenOrientation", None, TYPE_INT, 6),  # sensorLandscape
        (NS, "configChanges", None, TYPE_INT, config_changes),
        (NS, "launchMode", None, TYPE_INT, 3),  # singleInstance
        (NS, "exported", None, TYPE_BOOL, 0xFFFFFFFF),  # true
    ])

    # intent-filter
    w.start_tag(None, "intent-filter", [])

    w.start_tag(None, "action", [
        (NS, "name", "android.intent.action.MAIN", TYPE_STRING, 0),
    ])
    w.end_tag(None, "action")

    w.start_tag(None, "category", [
        (NS, "name", "android.intent.category.LAUNCHER", TYPE_STRING, 0),
    ])
    w.end_tag(None, "category")

    w.end_tag(None, "intent-filter")
    w.end_tag(None, "activity")
    w.end_tag(None, "application")
    w.end_tag(None, "manifest")

    w.end_namespace()

    return w.build()


if __name__ == '__main__':
    outpath = sys.argv[1] if len(sys.argv) > 1 else 'AndroidManifest.xml'
    data = build_manifest()
    with open(outpath, 'wb') as f:
        f.write(data)
    print(f"Wrote binary manifest: {outpath} ({len(data)} bytes)")
