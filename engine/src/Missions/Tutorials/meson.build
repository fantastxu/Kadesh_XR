tutorial_pp_command = [meson.get_compiler('c').cmd_array(), '-E', '-x', 'c', '@INPUT@']
if meson.get_compiler('c').get_id() == 'msvc'
    tutorial_pp_command = [meson.get_compiler('c').cmd_array(), '/nologo', '/EP', '/TC', '@INPUT@']
endif
# Quest build: controller wording for the English tutorial text (Tutorial1.kas).
if c_base_args.contains('-DHW_ENABLE_XR')
    tutorial_pp_command += ['-DHW_ENABLE_XR']
endif

tutorial_01_pp = custom_target('Tutorial1.kp',
                               input: 'Tutorial1.kas',
                               output: 'Tutorial1.kp',
                               capture: true,
                               command: tutorial_pp_command)

src_missions_tutorials = []

src_missions_tutorials += generator(exe_tools_kas2c,
                                    depends: exe_tools_kas2c,
                                    output: ['@BASENAME@.c', '@BASENAME@.h', '@BASENAME@.func.c'],
                                    arguments: ['@INPUT@', '@OUTPUT0@', '@OUTPUT1@', '@OUTPUT2@']).process(tutorial_01_pp)

inc_src_missions_tutorials = include_directories('.')
