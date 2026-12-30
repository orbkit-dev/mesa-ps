# Copyright 2026 Mikołaj Mikołajczyk
# SPDX-License-Identifier: MIT

radv_console_memory_files = files(
  'radv_console_memory.c',
  'radv_console_memory.h',
  'radv_console_platform.h',
)
radv_console_submit_files = radv_console_memory_files + files(
  'radv_console_cs.c',
  'radv_console_ring.c',
  'radv_console_ring.h',
  'radv_console_sync.c',
)
libradv_files += radv_console_submit_files + files(
  'radv_console_' + console_name + '.c',
  'radv_console_bo.c',
  'radv_console_winsys.c',
  'radv_console_winsys.h',
)
if console_name != 'host'
  libradv_files += files('radv_console_direct_memory.c')
endif
# A computer can stand in for each console's GPU.
if console_name != 'prospero'
  libradv_files += files('orbis_tile_tables.h', 'radv_console_orbis_gpu.c')
endif
if console_name != 'orbis'
  libradv_files += files('radv_console_prospero_gpu.c')
endif

if with_tests and console_name == 'host'
  foreach name, sources : {'memory' : radv_console_memory_files, 'submit' : radv_console_submit_files}
    test(
      'radv_console_' + name + '_test',
      executable(
        'radv_console_' + name + '_test',
        [sources, files('tests/radv_console_' + name + '_test.c')],
        include_directories : [
          inc_include, inc_src, inc_amd, inc_amd_common, include_directories('.', '../..'),
        ],
        link_with : [libamd_common],
        dependencies : [
          dep_thread, dep_m, idep_mesautil, idep_nir, idep_vulkan_util, idep_vulkan_runtime,
          idep_amd_generated_headers,
        ],
        c_args : radv_flags,
      ),
      suite : ['amd'],
    )
  endforeach
endif
