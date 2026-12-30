src_sdl = files(
    'NetworkInterface.c',
    'Queue.c',
    'TimeoutTimer.c',
    'Titan.c',
    'TitanInterfaceC.c',
    'avi.c',
    'font.c',
    'main.c',
    'mainrgn.c',
    'mixfft.c',
    'mouse.c',
    'prim2d.c',
    'prim3d.c',
    'render.c',
    'rglu.c',
    'rinit.c',
    'rlayer.c',
    'screenshot.c',
    'smixer.c',
    'soundlow.c',
    'sstream.c',
    'texreg.c',
    'utility.c',
    'xrcaps.c',
    'xrcmd.c',
    'xrctlpage.c',
    'xrfepatch.c',
    'xrglyph.c',
    'xrhandpic.c',
    'xrhelp.c',
    'xrradial.c',
)

if host_machine.system() == 'android'
    src_sdl += files('android_glue.c', 'gles_shim.c', 'xr.c', 'xrcheats.c', 'xrhand.c', 'xrhand_openxr.c', 'xrhands.c', 'xrmenu.c')
endif

src_sdl += files(
    'dct.c',
    'fqcodec.c',
    'fqeffect.c',
    'fquant.c',
)

# the tutorial's pictures of hands (scripts/import-hand-pictures.py), put into the program
hand_pictures = []
foreach name : [
    'fist_drag_d_overlay', 'fist_drag_hand', 'fist_drag_lr_overlay', 'fist_drag_overlay', 'fist_drag_u_overlay',
    'fist_pull_overlay', 'fist_push_overlay', 'fist_push_pull_hand', 'fist_push_pull_overlay',
    'index_pinch_drag_hand', 'index_pinch_drag_overlay', 'index_pinch_hand', 'index_pinch_overlay',
    'middle_pinch_drag_d_overlay', 'middle_pinch_drag_hand', 'middle_pinch_drag_lr_overlay',
    'middle_pinch_drag_overlay', 'middle_pinch_drag_u_overlay', 'middle_pinch_hand', 'middle_pinch_overlay',
    'middle_pinch_pull_overlay', 'middle_pinch_push_overlay',
    'middle_pinch_push_pull_hand', 'middle_pinch_push_pull_overlay',
    'palm_down_hand', 'palm_to_face_pinch_hand', 'palm_to_face_pinch_overlay', 'palm_up_hand', 'point_hand',
    'thumb_swipe_back_hand', 'thumb_swipe_back_overlay', 'thumb_swipe_forward_hand', 'thumb_swipe_forward_overlay',
    'thumb_swipe_left_hand', 'thumb_swipe_left_overlay', 'thumb_swipe_right_hand', 'thumb_swipe_right_overlay',
    'thumb_tap_hand', 'thumb_tap_overlay',
]
    hand_pictures += files('handpics' / name + '.png')
endforeach
src_sdl += custom_target('xrhandpic_png.c',
    input: hand_pictures,
    output: 'xrhandpic_png.c',
    command: [import('python').find_installation(), files('handpics/embed.py'), '@OUTPUT@', '@INPUT@'],
)

lib_sdl = static_library(
    'hw_sdl',
    src_sdl,
    c_args: c_args + [f'-DHOMEWORLD_BUILD_VERSION="@build_version@"'],
    dependencies: base_deps,
    include_directories: ['../Game', '../Ships', '../ThirdParty/CRC', '../ThirdParty/stb', '../ThirdParty/nanosvg'],
)

inc_src_sdl = include_directories('.')