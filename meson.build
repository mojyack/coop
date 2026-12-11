project('coop', 'cpp', version : '1.4.0', default_options : ['warning_level=3', 'werror=false', 'cpp_std=c++23'])
add_project_arguments('-Wfatal-errors', language: 'cpp')
add_project_arguments('-Wno-missing-field-initializers', language: 'cpp')

deps = []
if host_machine.system() == 'windows'
  cpp = meson.get_compiler('cpp')
  deps += [
    cpp.find_library('ws2_32'),
  ]
endif

coop = declare_dependency(dependencies : deps, include_directories: include_directories('include'))

install_subdir('include/coop', install_dir : 'include')

pkgconfig = import('pkgconfig')
pkgconfig.generate(
  description: 'C++ asynchronous coroutine runtime',
  name : 'coop',
)

if get_option('examples')
  executable('example', ['example/main.cpp'], dependencies : coop)
  executable('pipe-test', ['example/pipe-test.cpp'], dependencies : coop)
  overhead = executable('overhead', ['example/overhead.cpp'], dependencies : coop)
  benchmark('overhead', overhead)
endif

if get_option('freestanding_tests')
  freestanding = executable('freestanding-test',
    files(
      'tests/freestanding.cpp',
      'tests/noxx/malloc.cpp',
      'tests/support.cpp',
    ),
    cpp_args : ['-DCOOP_FREESTANDING', '-DNOXX_TEST'],
    include_directories : include_directories('tests'),
  )
  test('freestanding', freestanding)
endif
