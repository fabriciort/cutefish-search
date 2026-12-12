"""Native Wayland client for Cutefish 1.0 `cutefish_surface_blur_v1` (Liquid Glass) and `cutefish_window_hints_v1`.

Extracts `wl_display*` and `wl_surface*` from PyQt6 on Debian 13 (Qt 6.8/6.9) using
`PyQt6.sip.unwrapinstance` + `libQt6Gui.so.6`'s `QGuiApplication::resolveInterface` and
`QWindow::resolveInterface` (matching `cutefish-qt-plugins/platformtheme/waylandexport.cpp`),
and binds Cutefish's compositor protocols on a dedicated `wl_event_queue` so Qt's own Wayland
event loop is never disturbed.
"""

from __future__ import annotations

import ctypes
import ctypes.util
import os
import sys
from dataclasses import dataclass
from typing import Any


def _debug(msg: str) -> None:
    if os.environ.get("CUTEFISH_SPOTLIGHT_DEBUG"):
        print(f"[cutefish-spotlight:wayland] {msg}", file=sys.stderr, flush=True)


def to_wl_fixed(value: float) -> int:
    """Converts float to Wayland 24.8 signed fixed-point (`wl_fixed_t`)."""
    return int(round(value * 256.0))


@dataclass(frozen=True)
class CutefishGlassPreset:
    """Optical parameters tuned for macOS 26 Tahoe Spotlight Liquid Glass on Cutefish 1.0."""

    blur_sigma: float = 8.0
    bevel: float = 16.0
    depth: float = 14.0
    ior: float = 1.65
    profile: float = 2.6
    displacement: float = 22.0
    chroma: float = 0.035
    light_angle: float = 50.0
    specular_intensity: float = 0.0
    shininess: float = 42.0
    sheen: float = 0.06
    ambient_occlusion: float = 0.0
    ambient_occlusion_radius: float = 4.0
    saturation: float = 1.25
    tint_red: float = 0.10
    tint_green: float = 0.10
    tint_blue: float = 0.12
    tint_alpha: float = 0.56
    rim: float = 0.35

    @classmethod
    def for_theme(cls, dark: bool) -> "CutefishGlassPreset":
        if dark:
            return cls(
                tint_red=0.09,
                tint_green=0.10,
                tint_blue=0.12,
                tint_alpha=0.58,
                rim=0.32,
            )
        return cls(
            tint_red=0.98,
            tint_green=0.98,
            tint_blue=1.0,
            tint_alpha=0.62,
            rim=0.28,
        )


class WlMessage(ctypes.Structure):
    pass


class WlInterface(ctypes.Structure):
    pass


WlInterfacePtr = ctypes.POINTER(WlInterface)
WlInterfacePtrPtr = ctypes.POINTER(WlInterfacePtr)

WlMessage._fields_ = [
    ("name", ctypes.c_char_p),
    ("signature", ctypes.c_char_p),
    ("types", WlInterfacePtrPtr),
]

WlInterface._fields_ = [
    ("name", ctypes.c_char_p),
    ("version", ctypes.c_int),
    ("method_count", ctypes.c_int),
    ("methods", ctypes.POINTER(WlMessage)),
    ("event_count", ctypes.c_int),
    ("events", ctypes.POINTER(WlMessage)),
]


class WlArgument(ctypes.Union):
    _fields_ = [
        ("i", ctypes.c_int32),
        ("u", ctypes.c_uint32),
        ("f", ctypes.c_int32),
        ("s", ctypes.c_char_p),
        ("o", ctypes.c_void_p),
        ("n", ctypes.c_uint32),
        ("a", ctypes.c_void_p),
        ("h", ctypes.c_int32),
    ]


# cutefish_surface_blur_v1 request opcodes
BLUR_OP_DESTROY = 0
BLUR_OP_SET = 1
BLUR_OP_UNSET = 2
BLUR_OP_SET_GLASS = 3
BLUR_OP_UNSET_GLASS = 4
BLUR_OP_SET_GLASS_MATERIAL = 5
BLUR_OP_SET_GLASS_LIGHTING = 6
BLUR_OP_SET_GLASS_TINT = 7
BLUR_OP_SET_GLASS_SATURATION = 10
BLUR_OP_SET_GLASS_RIM = 11

# cutefish_window_hints_v1 request opcodes
HINTS_OP_DESTROY = 0
HINTS_OP_SET_SKIP_TASKBAR = 1
HINTS_OP_SET_ALWAYS_ON_TOP = 2
HINTS_OP_SET_RESIZE_ANCHOR = 3
HINTS_OP_SET_SHADOW = 11
HINTS_OP_SET_LEVEL = 15

HINTS_RESIZE_ANCHOR_CENTER = 1
HINTS_LEVEL_ABOVE_DOCK = 2

# Qt 6.8 Itanium C++ ABI vtable indices (verified against qt/qtbase 6.8 headers)
# QWaylandApplication: [0]=~dtor(), [1]=~dtor_del(), [2]=display()
_QWAYLAND_APP_DISPLAY_SLOT = 2
# QWaylandWindow (inherits QObject):
#   [0..2]=Q_OBJECT(metaObject,qt_metacast,qt_metacall), [3..4]=~dtor,
#   [5..11]=event/eventFilter/timerEvent/childEvent/customEvent/connectNotify/disconnectNotify,
#   [12]=surface()
_QWAYLAND_WIN_SURFACE_SLOT = 12


def _call_vtable_getter(obj_ptr: int, slot: int) -> int:
    """Invokes `void *(*fn)(const void *this)` at `vtable[slot]` safely on Itanium C++ ABI."""
    if not obj_ptr:
        return 0
    vtable_ptr = ctypes.c_void_p.from_address(obj_ptr).value
    if not vtable_ptr:
        return 0
    fn_addr = ctypes.c_void_p.from_address(vtable_ptr + slot * ctypes.sizeof(ctypes.c_void_p)).value
    if not fn_addr:
        return 0
    fn_type = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)
    res = fn_type(fn_addr)(ctypes.c_void_p(obj_ptr))
    return int(res or 0)


def _load_qt6_gui() -> ctypes.CDLL | None:
    for candidate in ("libQt6Gui.so.6", ctypes.util.find_library("Qt6Gui")):
        if not candidate:
            continue
        try:
            return ctypes.CDLL(candidate)
        except OSError:
            continue
    return None


def _unwrap_qt_ptr(obj: Any) -> int:
    if obj is None:
        return 0
    try:
        from PyQt6 import sip
        return int(sip.unwrapinstance(obj) or 0)
    except Exception:
        pass
    try:
        import sip  # type: ignore
        return int(sip.unwrapinstance(obj) or 0)
    except Exception:
        return 0


def get_qt_wayland_handles(app: Any, window: Any) -> tuple[int, int]:
    """Extracts raw (wl_display*, wl_surface*) from PyQt6 on Wayland via Qt 6.8 resolveInterface."""
    if not sys.platform.startswith("linux"):
        return 0, 0
    try:
        platform = str(app.platformName() or "").lower()
    except Exception:
        return 0, 0
    if "wayland" not in platform:
        return 0, 0

    qt_gui = _load_qt6_gui()
    if qt_gui is None:
        _debug("libQt6Gui.so.6 not found")
        return 0, 0

    wl_display = 0
    wl_surface = 0

    try:
        app_ptr = _unwrap_qt_ptr(app)
        if app_ptr:
            resolve_app = qt_gui._ZNK15QGuiApplication16resolveInterfaceEPKci
            resolve_app.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
            resolve_app.restype = ctypes.c_void_p
            wapp_iface = int(resolve_app(ctypes.c_void_p(app_ptr), b"QWaylandApplication", 1) or 0)
            if wapp_iface:
                wl_display = _call_vtable_getter(wapp_iface, _QWAYLAND_APP_DISPLAY_SLOT)
    except Exception as exc:
        _debug(f"resolve QWaylandApplication failed: {exc}")

    try:
        win_handle = window.windowHandle()
        win_ptr = _unwrap_qt_ptr(win_handle)
        if win_ptr:
            resolve_win = qt_gui._ZNK7QWindow16resolveInterfaceEPKci
            resolve_win.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
            resolve_win.restype = ctypes.c_void_p
            wwin_iface = int(resolve_win(ctypes.c_void_p(win_ptr), b"QWaylandWindow", 1) or 0)
            if wwin_iface:
                wl_surface = _call_vtable_getter(wwin_iface, _QWAYLAND_WIN_SURFACE_SLOT)
    except Exception as exc:
        _debug(f"resolve QWaylandWindow failed: {exc}")

    _debug(f"handles: wl_display={hex(wl_display)} wl_surface={hex(wl_surface)}")
    return wl_display, wl_surface


class CutefishWaylandBridge:
    """Binds `cutefish_surface_blur_v1` and `cutefish_window_hints_v1` safely on a private queue."""

    def __init__(self) -> None:
        self._lib: ctypes.CDLL | None = None
        self._display: int = 0
        self._blur_proxy: int = 0
        self._hints_proxy: int = 0
        self._initialized = False
        self._refs: list[Any] = []

    @property
    def has_blur(self) -> bool:
        return bool(self._blur_proxy)

    @property
    def has_hints(self) -> bool:
        return bool(self._hints_proxy)

    def _build_interfaces(self, lib: ctypes.CDLL) -> tuple[WlInterface, WlInterface]:
        wl_surface_iface = WlInterface.in_dll(lib, "wl_surface_interface")
        surf_ptr = ctypes.pointer(wl_surface_iface)
        null_ptr = WlInterfacePtr()

        def types_arr(n: int, first_is_surface: bool = True) -> WlInterfacePtrPtr:
            arr = (WlInterfacePtr * n)()
            for idx in range(n):
                arr[idx] = surf_ptr if (idx == 0 and first_is_surface) else null_ptr
            self._refs.append(arr)
            return ctypes.cast(arr, WlInterfacePtrPtr)

        t0 = WlInterfacePtrPtr()
        t1 = types_arr(1, True)
        t2 = types_arr(2, True)
        t3 = types_arr(3, True)
        t5 = types_arr(5, True)
        t6 = types_arr(6, True)
        t7 = types_arr(7, True)
        t8 = types_arr(8, True)
        t10 = types_arr(10, True)

        blur_methods = (WlMessage * 17)(
            WlMessage(b"destroy", b"", t0),
            WlMessage(b"set", b"oiiiii", t6),
            WlMessage(b"unset", b"o", t1),
            WlMessage(b"set_glass", b"o", t1),
            WlMessage(b"unset_glass", b"o", t1),
            WlMessage(b"set_glass_material", b"offfffff", t8),
            WlMessage(b"set_glass_lighting", b"offffff", t7),
            WlMessage(b"set_glass_tint", b"offff", t5),
            WlMessage(b"set_shape", b"oa", t2),
            WlMessage(b"unset_shape", b"o", t1),
            WlMessage(b"set_glass_saturation", b"of", t2),
            WlMessage(b"set_glass_rim", b"of", t2),
            WlMessage(b"set_over_subsurfaces", b"oiiiii", t6),
            WlMessage(b"unset_over_subsurfaces", b"o", t1),
            WlMessage(b"set_over_subsurfaces_shape", b"oa", t2),
            WlMessage(b"unset_over_subsurfaces_shape", b"o", t1),
            WlMessage(b"set_over_subsurfaces_fill", b"offffuffff", t10),
        )
        blur_iface = WlInterface(
            name=b"cutefish_surface_blur_v1",
            version=1,
            method_count=17,
            methods=blur_methods,
            event_count=0,
            events=None,
        )

        t_work_area = types_arr(6, False)
        hints_methods = (WlMessage * 16)(
            WlMessage(b"destroy", b"", t0),
            WlMessage(b"set_skip_taskbar", b"ou", t2),
            WlMessage(b"set_always_on_top", b"ou", t2),
            WlMessage(b"set_resize_anchor", b"ou", t2),
            WlMessage(b"set_server_resize", b"ou", t2),
            WlMessage(b"set_restore_id", b"os", t2),
            WlMessage(b"set_restore_size", b"oii", t3),
            WlMessage(b"set_placement_anchor", b"oiiiiuu", t7),
            WlMessage(b"unset_placement_anchor", b"o", t1),
            WlMessage(b"set_body_shape", b"oa", t2),
            WlMessage(b"unset_body_shape", b"o", t1),
            WlMessage(b"set_shadow", b"ou", t2),
            WlMessage(b"set_opacity", b"of", t2),
            WlMessage(b"hide_application", b"o", t1),
            WlMessage(b"set_fullscreen_bars", b"oiu", t3),
            WlMessage(b"set_level", b"ou", t2),
        )
        hints_events = (WlMessage * 3)(
            WlMessage(b"interactive_resize", b"ou", t2),
            WlMessage(b"work_area", b"siiiiu", t_work_area),
            WlMessage(b"fullscreen_reveal", b"oiu", t3),
        )
        hints_iface = WlInterface(
            name=b"cutefish_window_hints_v1",
            version=1,
            method_count=16,
            methods=hints_methods,
            event_count=3,
            events=hints_events,
        )

        self._refs.extend([wl_surface_iface, surf_ptr, blur_methods, blur_iface, hints_methods, hints_events, hints_iface])
        return blur_iface, hints_iface

    def connect(self, wl_display: int) -> bool:
        if self._initialized:
            return self.has_blur or self.has_hints
        self._initialized = True
        if not wl_display or not sys.platform.startswith("linux"):
            return False

        lib_name = ctypes.util.find_library("wayland-client") or "libwayland-client.so.0"
        try:
            lib = ctypes.CDLL(lib_name)
        except OSError:
            return False

        lib.wl_proxy_marshal_array_flags.argtypes = [
            ctypes.c_void_p,
            ctypes.c_uint32,
            ctypes.POINTER(WlInterface),
            ctypes.c_uint32,
            ctypes.c_uint32,
            ctypes.POINTER(WlArgument),
        ]
        lib.wl_proxy_marshal_array_flags.restype = ctypes.c_void_p
        lib.wl_proxy_add_listener.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
        lib.wl_proxy_add_listener.restype = ctypes.c_int
        lib.wl_proxy_get_version.argtypes = [ctypes.c_void_p]
        lib.wl_proxy_get_version.restype = ctypes.c_uint32
        lib.wl_proxy_destroy.argtypes = [ctypes.c_void_p]
        lib.wl_proxy_destroy.restype = None
        lib.wl_display_create_queue.argtypes = [ctypes.c_void_p]
        lib.wl_display_create_queue.restype = ctypes.c_void_p
        lib.wl_event_queue_destroy.argtypes = [ctypes.c_void_p]
        lib.wl_event_queue_destroy.restype = None
        lib.wl_proxy_create_wrapper.argtypes = [ctypes.c_void_p]
        lib.wl_proxy_create_wrapper.restype = ctypes.c_void_p
        lib.wl_proxy_wrapper_destroy.argtypes = [ctypes.c_void_p]
        lib.wl_proxy_wrapper_destroy.restype = None
        lib.wl_proxy_set_queue.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        lib.wl_proxy_set_queue.restype = None
        lib.wl_display_roundtrip_queue.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        lib.wl_display_roundtrip_queue.restype = ctypes.c_int
        lib.wl_display_flush.argtypes = [ctypes.c_void_p]
        lib.wl_display_flush.restype = ctypes.c_int

        self._lib = lib
        self._display = wl_display

        try:
            wl_registry_iface = WlInterface.in_dll(lib, "wl_registry_interface")
            blur_iface, hints_iface = self._build_interfaces(lib)
        except Exception as exc:
            _debug(f"interface setup failed: {exc}")
            return False

        # Dedicated event queue (exact pattern from cutefish-qt-plugins/platformtheme/waylandexport.cpp)
        queue = lib.wl_display_create_queue(ctypes.c_void_p(wl_display))
        if not queue:
            return False
        wrapper = lib.wl_proxy_create_wrapper(ctypes.c_void_p(wl_display))
        if not wrapper:
            lib.wl_event_queue_destroy(queue)
            return False
        lib.wl_proxy_set_queue(wrapper, queue)

        args_reg = (WlArgument * 1)()
        args_reg[0].o = None
        registry = lib.wl_proxy_marshal_array_flags(
            wrapper,
            1,  # wl_display::get_registry
            ctypes.byref(wl_registry_iface),
            1,
            0,
            args_reg,
        )
        lib.wl_proxy_wrapper_destroy(wrapper)
        if not registry:
            lib.wl_event_queue_destroy(queue)
            return False

        CB_INTERACTIVE = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32)
        CB_WORK_AREA = ctypes.CFUNCTYPE(
            None,
            ctypes.c_void_p,
            ctypes.c_void_p,
            ctypes.c_char_p,
            ctypes.c_int32,
            ctypes.c_int32,
            ctypes.c_int32,
            ctypes.c_int32,
            ctypes.c_uint32,
        )
        CB_FULLSCREEN = ctypes.CFUNCTYPE(
            None, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int32, ctypes.c_uint32
        )

        class HintsListener(ctypes.Structure):
            _fields_ = [
                ("interactive_resize", CB_INTERACTIVE),
                ("work_area", CB_WORK_AREA),
                ("fullscreen_reveal", CB_FULLSCREEN),
            ]

        hints_listener = HintsListener(
            CB_INTERACTIVE(lambda *_a: None),
            CB_WORK_AREA(lambda *_a: None),
            CB_FULLSCREEN(lambda *_a: None),
        )
        self._refs.append(hints_listener)

        def _bind_global(global_name: int, target_iface: WlInterface, version: int) -> int:
            bind_args = (WlArgument * 4)()
            bind_args[0].u = global_name
            bind_args[1].s = target_iface.name
            bind_args[2].u = version
            bind_args[3].o = None
            proxy = lib.wl_proxy_marshal_array_flags(
                registry,
                0,
                ctypes.byref(target_iface),
                version,
                0,
                bind_args,
            )
            return int(proxy or 0)

        CB_GLOBAL = ctypes.CFUNCTYPE(
            None, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_char_p, ctypes.c_uint32
        )
        CB_GLOBAL_REMOVE = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32)

        class RegistryListener(ctypes.Structure):
            _fields_ = [("global_", CB_GLOBAL), ("global_remove", CB_GLOBAL_REMOVE)]

        def _on_global(_data: Any, _reg: Any, name: int, interface: bytes, version: int) -> None:
            if interface == b"cutefish_surface_blur_v1" and not self._blur_proxy:
                self._blur_proxy = _bind_global(name, blur_iface, min(version, 1))
                _debug(f"bound cutefish_surface_blur_v1 -> {hex(self._blur_proxy)}")
            elif interface == b"cutefish_window_hints_v1" and not self._hints_proxy:
                proxy = _bind_global(name, hints_iface, min(version, 1))
                if proxy:
                    self._hints_proxy = proxy
                    lib.wl_proxy_add_listener(ctypes.c_void_p(proxy), ctypes.byref(hints_listener), None)
                    _debug(f"bound cutefish_window_hints_v1 -> {hex(self._hints_proxy)}")

        reg_listener = RegistryListener(
            CB_GLOBAL(_on_global),
            CB_GLOBAL_REMOVE(lambda *_a: None),
        )
        self._refs.append(reg_listener)

        lib.wl_proxy_add_listener(registry, ctypes.byref(reg_listener), None)
        lib.wl_display_roundtrip_queue(ctypes.c_void_p(wl_display), queue)

        # Move bound proxies back to the default display queue before destroying private queue
        if self._blur_proxy:
            lib.wl_proxy_set_queue(ctypes.c_void_p(self._blur_proxy), None)
        if self._hints_proxy:
            lib.wl_proxy_set_queue(ctypes.c_void_p(self._hints_proxy), None)
        lib.wl_proxy_destroy(registry)
        lib.wl_event_queue_destroy(queue)

        _debug(f"connected: has_blur={self.has_blur} has_hints={self.has_hints}")
        return self.has_blur or self.has_hints

    def _marshal(self, proxy: int, opcode: int, args: list[WlArgument]) -> None:
        if not self._lib or not proxy:
            return
        arr = (WlArgument * len(args))(*args)
        ver = self._lib.wl_proxy_get_version(ctypes.c_void_p(proxy))
        self._lib.wl_proxy_marshal_array_flags(
            ctypes.c_void_p(proxy),
            opcode,
            None,
            ver,
            0,
            arr,
        )

    def apply_window_hints(self, wl_surface: int) -> bool:
        """Applies Spotlight overlay hints (skip Dock/menu bar, float above dock, center resize)."""
        if not self._hints_proxy or not wl_surface:
            return False
        surf = WlArgument(o=wl_surface)
        self._marshal(self._hints_proxy, HINTS_OP_SET_SKIP_TASKBAR, [surf, WlArgument(u=1)])
        self._marshal(self._hints_proxy, HINTS_OP_SET_LEVEL, [surf, WlArgument(u=HINTS_LEVEL_ABOVE_DOCK)])
        self._marshal(self._hints_proxy, HINTS_OP_SET_RESIZE_ANCHOR, [surf, WlArgument(u=HINTS_RESIZE_ANCHOR_CENTER)])
        if self._lib and self._display:
            self._lib.wl_display_flush(ctypes.c_void_p(self._display))
        return True

    def apply_surface_effect(
        self,
        wl_surface: int,
        x: int,
        y: int,
        width: int,
        height: int,
        radius: int,
        effect: str = "glass",
        dark: bool = True,
    ) -> bool:
        """Applies Cutefish Liquid Glass or plain backdrop blur to `wl_surface`."""
        if not self._blur_proxy or not wl_surface or width <= 0 or height <= 0:
            return False

        surf = WlArgument(o=wl_surface)
        if effect == "solid":
            self._marshal(self._blur_proxy, BLUR_OP_UNSET_GLASS, [surf])
            self._marshal(self._blur_proxy, BLUR_OP_UNSET, [surf])
            if self._lib and self._display:
                self._lib.wl_display_flush(ctypes.c_void_p(self._display))
            return False

        self._marshal(
            self._blur_proxy,
            BLUR_OP_SET,
            [
                surf,
                WlArgument(i=int(x)),
                WlArgument(i=int(y)),
                WlArgument(i=int(width)),
                WlArgument(i=int(height)),
                WlArgument(i=max(0, int(radius))),
            ],
        )

        if effect == "blur":
            self._marshal(self._blur_proxy, BLUR_OP_UNSET_GLASS, [surf])
        else:
            preset = CutefishGlassPreset.for_theme(dark)
            self._marshal(self._blur_proxy, BLUR_OP_SET_GLASS, [surf])
            self._marshal(
                self._blur_proxy,
                BLUR_OP_SET_GLASS_MATERIAL,
                [
                    surf,
                    WlArgument(f=to_wl_fixed(preset.blur_sigma)),
                    WlArgument(f=to_wl_fixed(preset.bevel)),
                    WlArgument(f=to_wl_fixed(preset.depth)),
                    WlArgument(f=to_wl_fixed(preset.ior)),
                    WlArgument(f=to_wl_fixed(preset.profile)),
                    WlArgument(f=to_wl_fixed(preset.displacement)),
                    WlArgument(f=to_wl_fixed(preset.chroma)),
                ],
            )
            self._marshal(
                self._blur_proxy,
                BLUR_OP_SET_GLASS_LIGHTING,
                [
                    surf,
                    WlArgument(f=to_wl_fixed(preset.light_angle)),
                    WlArgument(f=to_wl_fixed(preset.specular_intensity)),
                    WlArgument(f=to_wl_fixed(preset.shininess)),
                    WlArgument(f=to_wl_fixed(preset.sheen)),
                    WlArgument(f=to_wl_fixed(preset.ambient_occlusion)),
                    WlArgument(f=to_wl_fixed(preset.ambient_occlusion_radius)),
                ],
            )
            self._marshal(
                self._blur_proxy,
                BLUR_OP_SET_GLASS_SATURATION,
                [surf, WlArgument(f=to_wl_fixed(preset.saturation))],
            )
            self._marshal(
                self._blur_proxy,
                BLUR_OP_SET_GLASS_TINT,
                [
                    surf,
                    WlArgument(f=to_wl_fixed(preset.tint_red)),
                    WlArgument(f=to_wl_fixed(preset.tint_green)),
                    WlArgument(f=to_wl_fixed(preset.tint_blue)),
                    WlArgument(f=to_wl_fixed(preset.tint_alpha)),
                ],
            )
            self._marshal(
                self._blur_proxy,
                BLUR_OP_SET_GLASS_RIM,
                [surf, WlArgument(f=to_wl_fixed(preset.rim))],
            )

        if self._lib and self._display:
            self._lib.wl_display_flush(ctypes.c_void_p(self._display))
        return True
