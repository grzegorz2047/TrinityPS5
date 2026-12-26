# SPDX-License-Identifier: MIT
project('trinityps5', 'c', version: '0.1.0', license: 'MIT', meson_version: '>=1.1',
  default_options: ['c_std=gnu11', 'warning_level=3', 'werror=true', 'buildtype=debugoptimized'])

threads = dependency('threads')
inc = include_directories('core/include')
core_sources = files('core/src/log.c', 'core/src/mem.c', 'core/src/session.c', 'core/src/status.c', 'core/src/title.c')
core = static_library('trinity_core', core_sources, include_directories: inc, dependencies: threads)
core_dep = declare_dependency(link_with: core, include_directories: inc, dependencies: threads)

executable('tpctl', 'tools/tpctl.c', dependencies: core_dep, install: true)

foreach name : ['mem', 'rest']
  test(name, executable('test_' + name, 'core/tests/test_' + name + '.c', dependencies: core_dep),
    workdir: meson.current_build_dir(), timeout: 60)
endforeach
