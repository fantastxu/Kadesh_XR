project(
	'homeworld',
	'c',
	# The "real" version displayed in-game is determined below. This is a fallback string that can be lazily updated whenever you feel like it.
	version: 'unspecified-1.2.2+',
	default_options: ['warning_level=3', 'c_std=gnu11', 'b_sanitize=address,undefined'],
)

build_version = get_option('build_version')
if build_version == ''
	git = find_program('git', required: false)
	if git.found()
		git_describe = run_command(
			git,
			'-C', meson.project_source_root(),
			'describe',
			'--always',
			'--tags',
			'--dirty=+',
			check: false,
		)
		if git_describe.returncode() == 0
			build_version = git_describe.stdout().strip()
		endif
	endif
endif
if build_version == ''
	build_version = meson.project_version()
endif
message('Build version: ' + build_version)

if get_option('b_sanitize') != 'none'
	warning(
		'Building with memory sanitizers on. If linking fails, try disabling them with `meson configure -Db_sanitize=none`.',
	)
endif

dep_sdl = dependency(
	'sdl2',
	not_found_message: 'SDL2 development files are required. See the dependency installation section in the platform build guide.'
)

base_deps = []

if host_machine.system() == 'android'
	cc = meson.get_compiler('c')
	base_deps += [
		cc.find_library('EGL'),
		cc.find_library('log'),
		dep_sdl,
		cc.find_library('m', required: false),
	]
	if get_option('android_renderer') == 'gl4es'
		# Static gl4es built by scripts/build-gl4es-android.sh; it dlopens libGLESv2/libEGL itself.
		gl4es_dir = meson.get_external_property('deps_dir')
		base_deps += declare_dependency(
			dependencies: [cc.find_library('gl4es', dirs: gl4es_dir / 'lib', static: true), cc.find_library('dl')],
			include_directories: include_directories(gl4es_dir / 'include/gl4es'),
		)
	else
		base_deps += [cc.find_library('GLESv1_CM')]
	endif
elif host_machine.system() != 'emscripten'
	base_deps += [
		dependency(
			'gl',
			not_found_message: 'OpenGL development files are required. On Debian/Ubuntu, install libgl-dev. See Linux/BUILD.md for other platforms.'
		),
		dep_sdl,
		meson.get_compiler('c').find_library('m', required: false),
	]
endif

c_base_args = [
	'-DHAVE_CONFIG_H',
	'-D_REENTRANT',
]

c_gcc_warning_args = [
	'-Wall',
	'-Wextra',
	# Treat all warnings as errors. We want all new code to be as safe & clean as possible
	'-Werror',

	# Ignore existing issues in the codebase
	# TODO: re-enable them one by one to fix them
	'-Wno-address', # 2 occurrences
	'-Wno-cast-function-type',
	'-Wno-enum-conversion', # 1 occurrence
	'-Wno-empty-body',
	'-Wno-format-security',
	'-Wno-format-zero-length',
	'-Wno-format',
	'-Wno-implicit-fallthrough',
	'-Wno-implicit-function-declaration',
	'-Wno-int-conversion', # 6 occurrences
	'-Wno-int-in-bool-context',
	'-Wno-int-to-pointer-cast',
	'-Wno-logical-not-parentheses',
	'-Wno-missing-field-initializers', # 1 occurrence
	'-Wno-misleading-indentation', # 2 occurrences
	'-Wno-parentheses',
	'-Wno-pointer-arith',
	'-Wno-pointer-to-int-cast',
	'-Wno-pointer-sign',
	'-Wno-sign-compare',
	'-Wno-type-limits',
	'-Wno-unused-but-set-parameter',
	'-Wno-unused-but-set-variable',
	'-Wno-unused-function',
	'-Wno-unused-parameter',
	'-Wno-unused-value',
	'-Wno-unused-variable',

	# TODO: Windows mingw build issues
	'-Wno-array-bounds',
	'-Wno-deprecated-declarations',

	# TODO: Linux gcc 13.2.0
	'-Wno-unused-result',
]

if meson.get_compiler('c').get_id() == 'msvc'
	c_base_args += [
		# MSVC equivalent of -Werror: treat enabled warnings as errors.
		# Meson's warning_level=3 maps to /W4 for MSVC; /Wall is too noisy for
		# this legacy codebase and system headers, so keep suppressions explicit.
		'/WX',
		'/source-charset:windows-1252',
		'/execution-charset:windows-1252',

		# Ignore existing issues in the codebase.
		# TODO: re-enable them one by one and prefer local pragmas for narrow
		# legacy sites, especially around 32-bit serialized pointer offsets.
		'/wd4005', # macro redefinition
		'/wd4013', # function undefined; assuming extern returning int
		'/wd4035', # no return value
		'/wd4018', # signed/unsigned mismatch
		'/wd4057', # pointer targets differ in signedness/qualifiers
		'/wd4090', # different const/volatile qualifiers
		'/wd4100', # unreferenced formal parameter
		'/wd4101', # unreferenced local variable
		'/wd4127', # conditional expression is constant
		'/wd4152', # function/data pointer conversion
		'/wd4189', # local variable initialized but not referenced
		'/wd4200', # nonstandard zero-sized array in struct/union
		'/wd4210', # nonstandard function given file scope
		'/wd4244', # conversion with possible data loss
		'/wd4245', # signed/unsigned conversion
		'/wd4389', # signed/unsigned equality mismatch
		'/wd4459', # declaration hides global declaration
		'/wd4505', # unreferenced local function removed
		'/wd4701', # potentially uninitialized local variable
		'/wd4702', # unreachable code
		'/wd4703', # potentially uninitialized local pointer
		'/wd4706', # assignment within conditional expression
		'/wd4996', # deprecated or unsafe CRT function
		'/wd4047', # pointer differs in indirection level
		'/wd4133', # incompatible pointer types
		'/wd4131', # old-style function declarator
		'/wd4146', # unary minus applied to unsigned type
		'/wd4267', # size_t conversion with possible data loss
		'/wd4305', # truncation from wider type
		'/wd4306', # conversion to pointer of greater size
		'/wd4310', # cast truncates constant value
		'/wd4311', # pointer truncation
		'/wd4312', # conversion to pointer of greater size
		'/wd4456', # declaration hides previous local declaration
		'/wd4457', # declaration hides function parameter
		'/wd4477', # format string/type mismatch
	]
else
	c_base_args += c_gcc_warning_args
endif

compiler = meson.get_compiler('c').get_id()
if compiler == 'gcc'
	c_base_args += [
		# TODO: fix warnings
		'-Wno-discarded-qualifiers',
		'-Wno-maybe-uninitialized',
		'-Wno-multistatement-macros',
		'-Wno-restrict',
		'-Wno-stringop-overflow',
		'-Wno-stringop-overread',

		# TODO: Windows mingw build issues
		'-Wno-stringop-truncation',
	]
elif compiler == 'clang' or compiler == 'emscripten'
	c_base_args += [
		# TODO: fix warnings
		'-Wno-constant-logical-operand',
		'-Wno-invalid-source-encoding',
		'-Wno-non-literal-null-conversion', # 1 occurrence
		'-Wno-sometimes-uninitialized',
		'-Wno-strict-prototypes',
		'-Wno-uninitialized', # 1 occurrence
	]
endif

if host_machine.cpu_family() != 'x86'
	c_base_args += ['-DGENERIC_ETGCALLFUNCTION']
endif

if host_machine.cpu_family() == 'x86_64'
	c_base_args += ['-DHW_PTR_64', '-DHW_PTR_64_FIX_ME']
elif host_machine.cpu_family() == 'x86'
	c_base_args += ['-malign-double', '-D_X86', '-msse']
elif host_machine.cpu_family() in ['arm']
	c_base_args += ['-DARM']
elif host_machine.cpu_family() in ['aarch64']
	c_base_args += ['-DARM', '-DHW_PTR_64', '-DHW_PTR_64_FIX_ME']
endif

# 1999 code often reads or passes locals before initializing them. Modern clang
# treats that as UB and the optimizer deletes the surrounding code (e.g. the
# NULL check in etgParseVariable). Zero-filling locals makes it deterministic.
c_base_args += meson.get_compiler('c').get_supported_arguments('-ftrivial-auto-var-init=zero')

if host_machine.system() == 'linux'
	base_deps += [dependency(
		'x11',
		not_found_message: 'X11 development files are required. On Debian/Ubuntu, install libx11-dev. See Linux/BUILD.md for other platforms.'
	)]
	c_base_args += ['-D_LINUX_FIX_ME', '-D_GNU_SOURCE']
elif host_machine.system() == 'darwin'
	base_deps += [dependency(
		'x11',
		not_found_message: 'X11 development files are required. See Mac/BUILD.md for installation instructions.'
	)]
	c_base_args += ['-D__APPLE___FIX_ANIM', '-D__APPLE___FIX_LAN', '-D__APPLE___FIX_MISC']

	if host_machine.cpu_family() == 'x86_64'
		c_base_args += ['-D__APPLE___64', '-D__APPLE___FIX_64']
	elif host_machine.cpu_family() == 'x86'
		c_base_args += ['-D__APPLE___86', '-D__APPLE___FIX_86']
	endif
elif host_machine.system() == 'windows'
	c_base_args += ['-D_LINUX_FIX_ME', '-D_GNU_SOURCE', '-D_WIN32', '-DWIN32', '-DWINDOWS']
elif host_machine.system() == 'android'
	c_base_args += ['-D_LINUX_FIX_ME', '-D_GNU_SOURCE']
	if get_option('android_renderer') == 'gl4es'
		# gl4es gives an ES 3 context, which is what OpenXR needs (src/SDL/xr.c).
		c_base_args += ['-DHW_USE_GL4ES', '-DHW_ENABLE_XR']
	else
		c_base_args += ['-DHW_ENABLE_GLES']
	endif
elif host_machine.system() == 'emscripten'
	base_deps += [subproject('demo-assets').get_variable('demo_assets_dep')]
	c_base_args += ['-D_LINUX_FIX_ME', '-D_GNU_SOURCE']
endif

if get_option('demo')
	c_base_args += ['-DHW_GAME_DEMO']
else
	c_base_args += ['-DHW_GAME_HOMEWORLD']
endif

if get_option('debug') and get_option('debug_asserts')
	c_args = c_base_args + '-DHW_BUILD_FOR_DEBUGGING'
else
	c_args = c_base_args + '-DHW_BUILD_FOR_DISTRIBUTION'
endif

if get_option('movies')
	warning(
		'Building with video cutscenes support. This requires a handful of extra dependencies (usually provided by FFMPEG). Disable with `meson configure -Dmovies=false`',
	)

	ffmpeg_not_found_message = 'FFmpeg development files are required for video cutscenes. Install the libav* development packages listed in Linux/BUILD.md, or configure with -Dmovies=false.'
	base_deps += [
		dependency('libavutil', not_found_message: ffmpeg_not_found_message),
		dependency('libswscale', not_found_message: ffmpeg_not_found_message),
		dependency('libavcodec', not_found_message: ffmpeg_not_found_message),
		dependency('libavformat', not_found_message: ffmpeg_not_found_message),
	]
	c_args += ['-DHW_ENABLE_MOVIES']
endif

if host_machine.system() == 'emscripten'
	emscripten_shared_args = [
		'--use-port=sdl2',
		'-Wno-int-conversion',
		'-pthread',
		'-gsource-map',
	]

	emscripten_compile_args = emscripten_shared_args
	emscripten_link_args = emscripten_shared_args + [
		'-lidbfs.js',
		'-sASSERTIONS=0',
		'-sWASM=1',
		'-sUSE_PTHREADS=1',
		'-sPTHREAD_POOL_SIZE=4',
		'-sLEGACY_GL_EMULATION=1',
		'-s', 'TOTAL_MEMORY=50331648',
		'-s', 'ALLOW_MEMORY_GROWTH=1',
		'--use-preload-plugins',

		'--preload-file', '../../subprojects/demo-assets-1.05/assets@/',
		'-o', 'homeworld.html',
	]

	add_project_arguments(emscripten_compile_args, language: ['c', 'cpp'])
	add_project_link_arguments(emscripten_link_args, language: ['c', 'cpp'])
endif

subdir('tools')
subdir('src')
subdir('tools/biggie')
subdir('tools/monochrome-btg')

if build_machine.cpu_family() == 'x86_64'
	subdir('tools/x86_64')
endif

if host_machine.system() == 'emscripten'
	fs = import('fs')
	copy = fs.copyfile('wasm/index.html')
endif

if host_machine.system() == 'emscripten'
	executable(
		meson.project_name(),
		src,
		include_directories: inc_src,
		link_with: [lib_sdl],
		c_args: c_args,
		install: true,
	)
elif host_machine.system() == 'android'
	# SDL's Android Java activity loads libmain.so and calls SDL_main.
	shared_library(
		'main',
		src,
		include_directories: inc_src,
		link_with: [lib_sdl],
		dependencies: base_deps,
		c_args: c_args,
		install: true,
	)
else
	executable(
		meson.project_name(),
		src,
		include_directories: inc_src,
		link_with: [lib_sdl],
		dependencies: base_deps,
		c_args: c_args,
		install: true,
	)
endif
