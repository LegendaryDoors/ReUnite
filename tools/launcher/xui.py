"""Read the XUI scenes of a later game's GUI files (a `txui` record of a .TRB: an "XUIB" binary, version 5, big-endian
as the Xbox 360's compiled .xur), as the launcher's model of the game's menus: their elements, properties, vector
figures (Bezier paths), texts and timelines. Standard library only (ReUnite, GPL-3.0).

Layout (version 5): a 20-byte header ("XUIB", u32 version, u32 flags, u16 tool version, u32 size, u16 section count),
with flag 1 ten u32 counts of the contents, then 12-byte section entries (name, offset, size), then the sections:
  STRN  the strings: u16 length (characters) + UTF-16BE each, back to back; referred to 1-based (0 = none).
  VECT  vectors: 3 x f32 each.          QUAT  quaternions: 4 x f32 each.
  CUST  the figures' paths: u32 size of what follows, f32 width, f32 height, u32 point count, then per point three
        (x, y) f32 pairs: the point, the control point coming in, the control point going out.
  DATA  the element tree. An element: u16 class (STRN index), u8 flags (1 properties, 2 children, 4 named frames and
        timelines); properties: u16 value count, then for each class of its hierarchy from the base class down a packed
        byte ((values - 1) << 3 | mask bytes; 0 = none) and its mask bytes (the last byte read covers the class's first
        eight properties, bit 0 the first), then the values in property order; children: u32 count, then each;
        named frames: u32 count, each {u16 name, u32 frame, u8 command, u16 target}; timelines (only with children):
        u32 count, each {u16 target element's Id, u32 property count, each {u8 (0x80 indexed | depth), u8 class
        (in the hierarchy from the element's class up), depth x u8 property index (through Fill/Gradient/Stroke), u32
        slot if indexed}, u32 keyframe count, each {u32 frame, u8 interpolation, u8 ease in, u8 ease out, u8 ease
        scale, then one value per property}}.
  Values: bool u8; integer/unsigned u32; string u16 STRN index; float f32; vector u32 VECT index; quaternion u32
  QUAT index; colour u8 A, R, G, B; custom u32 CUST offset; object (Fill, Gradient, Stroke): u16 value count, u8
  depth, mask bytes, values. An indexed property (a gradient's stops) is a u8 count then that many values.
The class tables are the game's own (the property names its XUI registers, in order). The DATA layout follows the
reading of XUR version 5 in SGCSam's XUIHelper (GPL-3.0, https://github.com/SGCSam/XUIHelper), checked against the
game's files: every scene must parse to the last byte with every count matching.
"""
import struct

# Property types.
B, I, U, S, F, V, Q, C, X, O = "bool", "int", "unsigned", "string", "float", "vector", "quat", "colour", "custom", "object"

CLASSES = {
    # name: (base, [(property, type, indexed)])
    # DesignTime is in the files (a bool at 12) though the game registers no such name.
    "XuiElement": (None, [("Id", S), ("Width", F), ("Height", F), ("Position", V), ("Scale", V), ("Rotation", Q),
                          ("Opacity", F), ("Anchor", U), ("Pivot", V), ("Show", B), ("BlendMode", U),
                          ("DisableTimelineRecursion", B), ("DesignTime", B), ("ColorWriteFlags", U),
                          ("ClipChildren", B)]),
    "XuiCanvas": ("XuiElement", []),
    "XuiGroup": ("XuiElement", []),
    "XuiVisual": ("XuiElement", []),
    "XuiControl": ("XuiElement", [("ClassOverride", S), ("Visual", S), ("Enabled", B), ("UnfocussedInput", B),
                                 ("NavLeft", S), ("NavRight", S), ("NavUp", S), ("NavDown", S), ("Text", S),
                                 ("ImagePath", S)]),
    "XuiScene": ("XuiControl", [("DefaultFocus", S), ("TransFrom", S), ("TransTo", S), ("TransBackFrom", S),
                                ("TransBackTo", S), ("InterruptTransitions", U), ("IgnorePresses", B)]),
    "XuiTabScene": ("XuiScene", [("TabCount", U), ("Wrap", B), ("UserInterrupt", B), ("VerticalTabs", B),
                                 ("NoAutoHide", B), ("DefaultTab", U)]),
    "XuiButton": ("XuiControl", [("PressKey", U)]),
    "XuiBackButton": ("XuiButton", []),
    "XuiNavButton": ("XuiButton", [("PressPath", S), ("StayVisible", B), ("SrcTransIndex", U), ("DestTransIndex", U)]),
    "XuiMsgBoxButton": ("XuiButton", [("MessageBoxCenter", B), ("MessageBoxVisual", S), ("MessageBoxTitle", S),
                                      ("MessageBoxText", S), ("MessageBoxButtons", S)]),
    "XuiCheckbox": ("XuiControl", [("PressKey", U)]),
    "XuiRadioButton": ("XuiControl", [("PressKey", U)]),
    "XuiRadioGroup": ("XuiControl", []),
    "XuiLabel": ("XuiControl", []),
    "XuiCaret": ("XuiControl", []),
    "XuiEdit": ("XuiControl", [("TextLimit", I), ("AllowedChars", S), ("PasswordChar", S), ("ReadOnly", B),
                               ("Multiline", B), ("SmoothScroll", B)]),
    "XuiHtmlControl": ("XuiControl", []),
    "XuiList": ("XuiControl", [("Wrap", B)]),
    "XuiCommonList": ("XuiList", [("ItemsText", S), ("ItemsImage", S), ("ItemsNavPath", S)]),
    "XuiListItem": ("XuiCheckbox", [("Layout", U), ("Checkable", B), ("SelectedSize", V), ("KeepSizeUnfocused", B),
                                    ("InterItemSpacing", V)]),
    "XuiProgressBar": ("XuiControl", [("RangeMin", I), ("RangeMax", I), ("Value", I)]),
    "XuiSlider": ("XuiControl", [("RangeMin", I), ("RangeMax", I), ("Value", I), ("Step", I), ("Vertical", B),
                                 ("AccelInc", I), ("AccelTime", U)]),
    "XuiScrollEnd": ("XuiControl", [("Direction", U)]),
    "XuiFigure": ("XuiElement", [("Stroke", O), ("Fill", O), ("Closed", B), ("Points", X)]),
    "XuiImage": ("XuiElement", [("SizeMode", U), ("ImagePath", S), ("BrushFlags", U)]),
    "XuiImagePresenter": ("XuiElement", [("SizeMode", U), ("DataAssociation", U), ("BrushFlags", U)]),
    "XuiNineGrid": ("XuiElement", [("TextureFileName", S), ("LeftOffset", U), ("TopOffset", U), ("RightOffset", U),
                                   ("BottomOffset", U), ("NoCenter", B)]),
    "XuiText": ("XuiElement", [("Text", S), ("TextColor", C), ("DropShadowColor", C), ("PointSize", F), ("Font", S),
                               ("TextStyle", U), ("LineSpacingAdjust", I)]),
    "XuiTextPresenter": ("XuiElement", [("TextColor", C), ("DropShadowColor", C), ("PointSize", F), ("Font", S),
                                        ("TextStyle", U), ("LineSpacingAdjust", I), ("DataAssociation", U)]),
    "XuiHtmlElement": ("XuiElement", [("Text", S)]),
    "XuiHtmlPresenter": ("XuiElement", [("DataAssociation", I)]),
    # The sounds: the game's XUI registers XuiSound, XuiSoundXACT and XuiSoundXAudio as names of one class (Cue,
    # SoundBank, WaveBank; an XAudio sound's file is its Cue) over a sound base class (State, Loop, Finish, Volume),
    # as its property lookups by name number them (each class's own from 0, then its base's).
    "XuiSoundBase": ("XuiElement", [("State", U), ("Loop", B), ("Finish", B), ("Volume", F)]),
    "XuiSound": ("XuiSoundBase", [("Cue", S), ("SoundBank", S), ("WaveBank", S)]),
    "XuiSoundXACT": ("XuiSoundBase", [("Cue", S), ("SoundBank", S), ("WaveBank", S)]),
    "XuiSoundXAudio": ("XuiSoundBase", [("Cue", S), ("SoundBank", S), ("WaveBank", S)]),
    "XuiVideo": ("XuiElement", [("File", S), ("SizeMode", U), ("Pause", B), ("Loop", B), ("Volume", F)]),
}
# The compound properties' classes.
OBJECTS = {
    "Fill": [("FillType", U), ("FillColor", C), ("TextureFileName", S), ("Gradient", O), ("Translation", V),
             ("Scale", V), ("Rotation", F), ("WrapX", U), ("WrapY", U), ("BrushFlags", U)],
    "Gradient": [("Radial", B), ("NumStops", I), ("StopColor", C, True), ("StopPos", F, True)],
    "Stroke": [("StrokeWidth", F), ("StrokeColor", C)],
}


def hierarchy(name):
    """The class and its bases, base first."""
    out = []
    while name is not None:
        if name not in CLASSES:
            raise ValueError(f"unknown XUI class {name}")
        out.append(name)
        name = CLASSES[name][0]
    return out[::-1]


def _defs(props):
    return [(p[0], p[1], len(p) > 2 and p[2]) for p in props]


def _count(values):
    """The values a property block announces: each item of an indexed property counts."""
    return sum(len(v) if isinstance(v, list) else 1 for v in values.values())


class Element:
    __slots__ = ("cls", "props", "children", "frames", "timelines", "parent")

    def __init__(self, cls):
        self.cls, self.props, self.children, self.frames, self.timelines, self.parent = cls, {}, [], [], [], None

    @property
    def id(self):
        return self.props.get("Id", "")

    def __repr__(self):
        return f"<{self.cls} {self.id!r}>"

    def walk(self):
        yield self
        for c in self.children:
            yield from c.walk()

    def find(self, element_id):
        return next((e for e in self.walk() if e.id == element_id), None)


class Path:
    """A figure's outline: width, height and points ((x, y), incoming control, outgoing control)."""
    __slots__ = ("width", "height", "points")

    def __init__(self, width, height, points):
        self.width, self.height, self.points = width, height, points

    def polygon(self, steps=16, closed=True):
        """The outline flattened: each segment a cubic from a point (its outgoing control) to the next (its incoming
        control), `steps` pieces each."""
        pts, out = self.points, []
        n = len(pts) if closed else len(pts) - 1
        for j in range(n):
            (a, _, b), (e, c, _) = pts[j], pts[(j + 1) % len(pts)]
            for k in range(steps):
                t = k / steps
                u = 1 - t
                out.append((u * u * u * a[0] + 3 * u * u * t * b[0] + 3 * u * t * t * c[0] + t * t * t * e[0],
                            u * u * u * a[1] + 3 * u * u * t * b[1] + 3 * u * t * t * c[1] + t * t * t * e[1]))
        if not closed and pts:
            out.append(pts[-1][0])
        return out


class Scene:
    """A parsed XUIB: its strings, vectors, quaternions, paths (by CUST offset) and the root element."""

    def __init__(self, blob):
        magic, self.version, self.flags, self.tool, size, count = struct.unpack_from(">4sIIHIH", blob, 0)
        if magic != b"XUIB" or self.version != 5:
            raise ValueError(f"not an XUIB version 5 scene ({magic!r}, {self.version if magic == b'XUIB' else '?'})")
        self.sections = {}
        table = 20 + (40 if self.flags & 1 else 0)  # flag 1: ten u32 counts of the scene's contents first
        for i in range(count):
            name, off, sz = struct.unpack_from(">4sII", blob, table + 12 * i)
            if off + sz > len(blob):
                raise ValueError(f"section {name!r} past the end")
            self.sections[name.decode("latin-1")] = (off, sz)
        self.blob = blob
        self.strings = self._strings()
        self.vectors = self._floats("VECT", 3)
        self.quats = self._floats("QUAT", 4)
        self.paths = self._paths()
        off, sz = self.sections["DATA"]
        self.pos, self.end = off, off + sz
        self.root = self._element(None)
        if self.pos != self.end:
            raise ValueError(f"DATA: {self.end - self.pos} bytes left after the tree")

    # ---- sections ----
    def _strings(self):
        out = []
        if "STRN" not in self.sections:
            return out
        pos, sz = self.sections["STRN"]
        end = pos + sz
        while pos + 2 <= end:
            n = struct.unpack_from(">H", self.blob, pos)[0]
            if pos + 2 + 2 * n > end:
                raise ValueError("STRN: a string past the end")
            out.append(self.blob[pos + 2:pos + 2 + 2 * n].decode("utf-16-be"))
            pos += 2 + 2 * n
        return out

    def _floats(self, name, n):
        if name not in self.sections:
            return []
        pos, sz = self.sections[name]
        return [struct.unpack_from(f">{n}f", self.blob, pos + 4 * n * i) for i in range(sz // (4 * n))]

    def _paths(self):
        out = {}
        if "CUST" not in self.sections:
            return out
        base, sz = self.sections["CUST"]
        pos, end = base, base + sz
        while pos + 16 <= end:
            n, w, h, count = struct.unpack_from(">IffI", self.blob, pos)
            if 12 + 24 * count != n or pos + 4 + n > end:
                raise ValueError(f"CUST+{pos - base:#x}: a path of {count} points in {n} bytes")
            pts = []
            for i in range(count):
                v = struct.unpack_from(">6f", self.blob, pos + 16 + 24 * i)
                pts.append(((v[0], v[1]), (v[2], v[3]), (v[4], v[5])))
            out[pos - base] = Path(w, h, pts)
            pos += 4 + n
        return out

    # ---- DATA ----
    def _take(self, fmt):
        size = struct.calcsize(fmt)
        if self.pos + size > self.end:
            raise ValueError("DATA cut short")
        v = struct.unpack_from(fmt, self.blob, self.pos)
        self.pos += size
        return v if len(v) > 1 else v[0]

    def string(self, index):
        if index == 0:
            return ""
        if not 1 <= index <= len(self.strings):
            raise ValueError(f"string {index} of {len(self.strings)}")
        return self.strings[index - 1]

    def _value(self, name, kind, indexed, read_count=True):
        if indexed and read_count:
            return [self._value(name, kind, False) for _ in range(self._take(">B"))]
        if kind == B:
            return self._take(">B") != 0
        if kind == I:
            return self._take(">i")
        if kind == U:
            return self._take(">I")
        if kind == S:
            return self.string(self._take(">H"))
        if kind == F:
            return self._take(">f")
        if kind == V:
            i = self._take(">I")
            if i >= len(self.vectors):
                raise ValueError(f"vector {i} of {len(self.vectors)}")
            return self.vectors[i]
        if kind == Q:
            i = self._take(">I")
            if i >= len(self.quats):
                raise ValueError(f"quaternion {i} of {len(self.quats)}")
            return self.quats[i]
        if kind == C:
            a, r, g, b = self._take(">4B")
            return (r, g, b, a)
        if kind == X:
            off = self._take(">I")
            if off not in self.paths:
                raise ValueError(f"no path at CUST+{off:#x}")
            return self.paths[off]
        if kind == O:
            count = self._take(">H")
            self._take(">B")  # the compound's depth
            defs = _defs(OBJECTS[name])
            values = self._masked(defs, (len(defs) + 7) // 8)
            if _count(values) != count:
                raise ValueError(f"{name}: {_count(values)} values, {count} announced")
            return values
        raise ValueError(f"type {kind}")

    def _masked(self, defs, nmasks):
        masks = [self._take(">B") for _ in range(nmasks)][::-1]
        out = {}
        for i, m in enumerate(masks):
            for j in range(8):
                if m & (1 << j):
                    k = 8 * i + j
                    if k >= len(defs):
                        raise ValueError(f"property {k} of {len(defs)}")
                    name, kind, indexed = defs[k]
                    out[name] = self._value(name, kind, indexed)
        return out

    def _element(self, parent):
        cls = self.string(self._take(">H"))
        flags = self._take(">B")
        e = Element(cls)
        e.parent = parent
        if flags & 1:
            count = self._take(">H")
            for name in hierarchy(cls):
                packed = self._take(">B")
                if packed == 0:
                    continue
                try:
                    got = self._masked(_defs(CLASSES[name][1]), packed & 7)
                except ValueError as ex:
                    raise ValueError(f"{cls} {e.id!r} (class {name}, packed {packed:#x}, at DATA+"
                                     f"{self.pos - self.sections['DATA'][0]:#x}): {ex}") from None
                if _count(got) != (packed >> 3) + 1:
                    raise ValueError(f"{cls} {e.id!r}: {name} gave {_count(got)} values, packed {packed:#x}")
                e.props.update(got)
            if _count(e.props) != count:
                raise ValueError(f"{cls} {e.id!r}: {_count(e.props)} values, {count} announced")
        if flags & 2:
            for _ in range(self._take(">I")):
                e.children.append(self._element(e))
        if flags & 4:
            for _ in range(self._take(">I")):
                name, frame, command, target = self._take(">HIBh")
                e.frames.append((self.string(name), frame, command, self.string(target) if target > 0 else ""))
            if e.children:
                for _ in range(self._take(">I")):
                    e.timelines.append(self._timeline(e))
        return e

    def _timeline(self, owner):
        target_id = self.string(self._take(">H"))
        target = next((c for c in owner.walk() if c is not owner and c.id == target_id), None)
        if target is None:
            raise ValueError(f"timeline of {owner.id!r}: no element {target_id!r}")
        chain = hierarchy(target.cls)[::-1]  # the element's class first
        props = []
        for _ in range(self._take(">I")):
            packed, ci = self._take(">BB")
            depth, indexed = packed & 0x7F, bool(packed & 0x80)
            if ci >= len(chain):
                raise ValueError(f"timeline of {target_id!r}: class {ci} of {len(chain)}")
            defs = _defs(CLASSES[chain[ci]][1])
            path = []
            kind = None
            for level in range(max(depth, 1)):
                k = self._take(">B") if depth else 0
                if k >= len(defs):
                    raise ValueError(f"timeline of {target_id!r}: property {k} of {len(defs)}")
                name, kind, idx = defs[k]
                path.append(name)
                if level < depth - 1:
                    if kind != O:
                        raise ValueError(f"timeline of {target_id!r}: {name} is no compound")
                    defs = _defs(OBJECTS[name])
            slot = self._take(">i") if indexed else None
            props.append((".".join(path), kind, slot))
        keys = []
        for _ in range(self._take(">I")):
            frame, interp, ease_in, ease_out, ease_scale = self._take(">IBBBB")
            values = [self._value(p.rsplit(".", 1)[-1], kind, False, read_count=False) for p, kind, _ in props]
            keys.append((frame, interp, ease_in, ease_out, ease_scale, values))
        return target, props, keys


def scene_of(trb):
    """The Scene of a .TRB's `txui` record (ttl.tsfl(): +4 the scene file's name, +8 its XUIB)."""
    import ttl
    c = ttl.tsfl(trb)
    for sym, si, off in ttl.symbols(c):
        if sym == "txui":
            bs, at = ttl._pointer(c, si, off + 8)
            return Scene(c["sections"][bs][1][at:])
    raise ValueError("no txui record")
