project(
    'DRMLease',
    'c', 'cpp',
    version : '0.1.0',
    meson_version: '>= 0.60.0',
    default_options: [
        'warning_level=2',
        'cpp_std=c++20',
    ]
)

cz_core_dep = dependency('cz-core')
cz_skia_dep = dependency('cz-skia')
cz_ream_dep = dependency('cz-ream')
cz_srm_dep = dependency('cz-srm')
wl_cli_dep = dependency('wayland-client')

subdir('clients/drm-lease')