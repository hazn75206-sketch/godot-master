TERMUX_PKG_HOMEPAGE=https://godotengine.org
TERMUX_PKG_DESCRIPTION="Advanced cross-platform 2D and 3D game engine (custom master build)"
TERMUX_PKG_LICENSE="MIT"
TERMUX_PKG_MAINTAINER="@local"
TERMUX_PKG_VERSION="@GODOT_VERSION@"
TERMUX_PKG_REVISION=1
TERMUX_PKG_SRCURL="@GODOT_SRCURL@"
TERMUX_PKG_SHA256="@GODOT_SHA256@"
TERMUX_PKG_DEPENDS="brotli, ca-certificates, fontconfig, freetype, glu, libandroid-execinfo, libc++, libenet, libgraphite, libjpeg-turbo, libogg, libtheora, libvorbis, libwebp, libwslay, libxcursor, libxi, libxinerama, libxkbcommon, libxrandr, mbedtls, miniupnpc, opengl, pcre2, python, sdl3, zlib, zstd"
TERMUX_PKG_BUILD_DEPENDS="pulseaudio, yasm, ccache"
TERMUX_PKG_PYTHON_COMMON_BUILD_DEPS="scons"
TERMUX_PKG_AUTO_UPDATE=false
TERMUX_PKG_BUILD_IN_SRC=true

termux_step_make() {
	local to_unbundle="" system_libs=""

	to_unbundle+="brotli "
	to_unbundle+="enet "
	to_unbundle+="freetype "
	to_unbundle+="graphite "
	to_unbundle+="libjpeg-turbo "
	to_unbundle+="libogg "
	to_unbundle+="libtheora "
	to_unbundle+="libvorbis "
	to_unbundle+="libwebp "
	to_unbundle+="mbedtls "
	to_unbundle+="miniupnpc "
	to_unbundle+="sdl "
	to_unbundle+="wslay "
	to_unbundle+="zlib "
	to_unbundle+="zstd "

	for _lib in $to_unbundle; do
		rm -fr thirdparty/$_lib
		system_libs+="builtin_${_lib//-/_}=no "
	done

	echo "$system_libs"

	local _ARCH
	case $TERMUX_ARCH in
		aarch64) _ARCH=arm64;;
		arm) _ARCH=arm32;;
		x86_64) _ARCH=x86_64;;
		i686) _ARCH=x86_32;;
	esac

	local ccache="$(command -v ccache)"

	export CCACHE_DIR="${CCACHE_DIR:-$HOME/.ccache}"
	export CCACHE_BASEDIR="$TERMUX_PKG_SRCDIR"
	export CCACHE_NOHASHDIR=1
	export CCACHE_COMPRESS=1
	export CCACHE_MAXSIZE=6G

	local debug=""
	if [[ "$TERMUX_DEBUG_BUILD" == "true" ]]; then
		debug+="debug_symbols=yes "
		debug+="optimize=debug "
	fi

	export BUILD_NAME=termux
	scons -j${TERMUX_PKG_MAKE_PROCESSES:-4} \
		use_static_cpp=no \
		colored=yes \
		platform=linuxbsd \
		alsa=no \
		execinfo=yes \
		pulseaudio=yes \
		udev=no \
		dbus=no \
		speechd=no \
		accesskit=no \
		x11=yes \
		wayland=no \
		libdecor=no \
		module_camera_enabled=no \
		arch=$_ARCH \
		system_certs_path=$TERMUX_PREFIX/etc/tls/cert.pem \
		use_llvm=yes \
		AR="$(command -v $AR)" \
		CC="$(command -v $CC)" \
		CXX="$(command -v $CXX)" \
		OBJCOPY="$(command -v $OBJCOPY)" \
		STRIP="$(command -v $STRIP)" \
		cflags="$CPPFLAGS $CFLAGS -D__TERMUX__" \
		cxxflags="$CPPFLAGS $CXXFLAGS -D__TERMUX__" \
		linkflags="$LDFLAGS -landroid-execinfo -lturbojpeg" \
		c_compiler_launcher="$ccache" \
		cpp_compiler_launcher="$ccache" \
		CPPPATH="$TERMUX_PREFIX/include" \
		LIBPATH="$TERMUX_PREFIX/lib" \
		$system_libs \
		$debug \
		verbose=1

	mv $TERMUX_PKG_BUILDDIR/bin/godot.linuxbsd.editor.$_ARCH.llvm $TERMUX_PKG_BUILDDIR/bin/godot.linuxbsd.editor.llvm
}

termux_step_make_install() {
	install -Dm644 misc/dist/linux/org.godotengine.Godot.desktop \
		"$TERMUX_PREFIX/share/applications/godot-master.desktop"
	install -Dm644 misc/logo/icon.svg \
		"$TERMUX_PREFIX/share/pixmaps/godot-master.svg"
	install -Dm644 LICENSE.txt \
		"$TERMUX_PREFIX/share/licenses/godot-master/LICENSE"
	install -Dm755 "$TERMUX_PKG_BUILDDIR/bin/godot.linuxbsd.editor.llvm" \
		"$TERMUX_PREFIX/bin/godot-master"
	install -Dm644 "$TERMUX_PKG_BUILDDIR/misc/dist/linux/godot.6" \
		"$TERMUX_PREFIX/share/man/man6/godot-master.6"
	install -Dm644 "$TERMUX_PKG_BUILDDIR/misc/dist/linux/org.godotengine.Godot.xml" \
		"$TERMUX_PREFIX/share/mime/packages/godot-master.xml"
}
