#!/usr/bin/env python3
"""
Morrowind Multiplayer setup + launcher for Linux (Ubuntu and friends).

First run (setup):   python3 morrowind-multiplayer.py
After that:          click "Morrowind Multiplayer" in your apps menu, or run
                     ~/Games/TES3MP/morrowind-multiplayer.py play

What it does:
  * downloads the official TES3MP 0.8.1 Linux build (checksum-checked) to ~/Games/TES3MP
  * fetches the few system libraries the build needs if your Ubuntu doesn't have them
    (from the Ubuntu 24.04 archive, unpacked next to the game: no sudo, nothing system-wide)
  * finds your Morrowind (Steam, GOG/Heroic/Lutris/Bottles, disc under Wine, other drives, or a folder you pick)
  * writes its own openmw.cfg and settings.cfg in ~/Games/TES3MP/config/openmw (your own OpenMW's ~/.config/openmw is not touched)
  * asks for the server password once
  * every time you play: syncs the server's mods and server address from the mod list, then starts the game

It never downloads or copies Morrowind's own game files.
Only the Python 3 standard library is used; zenity (installed on Ubuntu) is used for windows if present.
"""

import hashlib, json, os, re, shutil, subprocess, sys, tarfile, tempfile, time, urllib.request, zipfile, zlib

# ---------------------------------------------------------------- settings
SERVER_ADDRESS = "166.113.124.194"
SERVER_PORT = 25565
MANIFEST_URL = "https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/manifest.json"
ICON_URL = "https://github.com/mrshmonke/tes3mp-modpack/raw/main/installer/morrowind-multiplayer.png"

TES3MP_URL = ("https://github.com/TES3MP/TES3MP/releases/download/tes3mp-0.8.1/"
              "tes3mp-GNU+Linux-x86_64-release-0.8.1-68954091c5-6da3fdea59.tar.gz")
TES3MP_SHA256 = "3f033c3d42054ad5ce469664e7d3c513199e18a3fccf88751be3635d13dfc242"

# Libraries from Ubuntu 24.04, fetched only for what the system lacks (newer distros dropped some).
U = "https://archive.ubuntu.com/ubuntu/"
# soname -> Ubuntu 24.04 (noble release pocket, never removed) package that provides it
SONAME_DEBS = {
    "libasound.so.2": "libasound2t64_1.2.11-1build2_amd64.deb",
    "libcairo.so.2": "libcairo2_1.18.0-3build1_amd64.deb",
    "libfontconfig.so.1": "libfontconfig1_2.15.0-1.1ubuntu2_amd64.deb",
    "libfreetype.so.6": "libfreetype6_2.13.2+dfsg-1build3_amd64.deb",
    "libatomic.so.1": "libatomic1_14-20240412-0ubuntu1_amd64.deb",
    "libglib-2.0.so.0": "libglib2.0-0t64_2.80.0-6ubuntu1_amd64.deb",
    "libgobject-2.0.so.0": "libglib2.0-0t64_2.80.0-6ubuntu1_amd64.deb",
    "libgnutls.so.30": "libgnutls30t64_3.8.3-1.1ubuntu3_amd64.deb",
    "libicudata.so.74": "libicu74_74.2-1ubuntu3_amd64.deb",
    "libicui18n.so.74": "libicu74_74.2-1ubuntu3_amd64.deb",
    "libicuuc.so.74": "libicu74_74.2-1ubuntu3_amd64.deb",
    "libgssapi_krb5.so.2": "libgssapi-krb5-2_1.20.1-6ubuntu2_amd64.deb",
    "libmp3lame.so.0": "libmp3lame0_3.100-6build1_amd64.deb",
    "liblz4.so.1": "liblz4-1_1.9.4-1build1_amd64.deb",
    "libbsd.so.0": "libbsd0_0.12.1-1build1_amd64.deb",
    "libdrm.so.2": "libdrm2_2.4.120-2build1_amd64.deb",
    "libgcrypt.so.20": "libgcrypt20_1.10.3-2build1_amd64.deb",
    "librsvg-2.so.2": "librsvg2-2_2.58.0+dfsg-1build1_amd64.deb",
    "libtheoradec.so.1": "libtheora0_1.1.1+dfsg.1-16.1build3_amd64.deb",
    "libtheoraenc.so.1": "libtheora0_1.1.1+dfsg.1-16.1build3_amd64.deb",
    "libvdpau.so.1": "libvdpau1_1.5-2build1_amd64.deb",
    "libvorbis.so.0": "libvorbis0a_1.3.7-1build3_amd64.deb",
    "libvorbisenc.so.2": "libvorbisenc2_1.3.7-1build3_amd64.deb",
    "libwebpmux.so.3": "libwebpmux3_1.3.2-0.4build3_amd64.deb",
    "libXcursor.so.1": "libxcursor1_1.2.1-1build1_amd64.deb",
    "libXext.so.6": "libxext6_1.3.4-1build2_amd64.deb",
    "libXi.so.6": "libxi6_1.8.1-1build1_amd64.deb",
    "libXinerama.so.1": "libxinerama1_1.1.4-3build1_amd64.deb",
    "libxkbcommon.so.0": "libxkbcommon0_1.6.0-1build1_amd64.deb",
    "libxml2.so.2": "libxml2_2.9.14+dfsg-1.3ubuntu3_amd64.deb",
    "libXrandr.so.2": "libxrandr2_1.5.2-2build1_amd64.deb",
    "libXss.so.1": "libxss1_1.2.3-1build3_amd64.deb",
    "libXxf86vm.so.1": "libxxf86vm1_1.1.4-1build4_amd64.deb",
    "libnuma.so.1": "libnuma1_2.0.18-1build1_amd64.deb",
    "libopenjp2.so.7": "libopenjp2-7_2.5.0-2build3_amd64.deb",
    "libopus.so.0": "libopus0_1.4-1build1_amd64.deb",
    "libpcre2-16.so.0": "libpcre2-16-0_10.42-4ubuntu2_amd64.deb",
    "libpulse-simple.so.0": "libpulse0_16.1+dfsg1-2ubuntu10_amd64.deb",
    "libpulse.so.0": "libpulse0_16.1+dfsg1-2ubuntu10_amd64.deb",
    "libsnappy.so.1": "libsnappy1v5_1.1.10-1build1_amd64.deb",
    "libspeex.so.1": "libspeex1_1.2.1-2ubuntu2_amd64.deb",
    "libtwolame.so.0": "libtwolame0_0.4.0-2build3_amd64.deb",
    "libwavpack.so.1": "libwavpack1_5.6.0-1build1_amd64.deb",
    "libwayland-client.so.0": "libwayland-client0_1.22.0-2.1build1_amd64.deb",
    "libwayland-cursor.so.0": "libwayland-cursor0_1.22.0-2.1build1_amd64.deb",
    "libwayland-egl.so.1": "libwayland-egl1_1.22.0-2.1build1_amd64.deb",
    "liblzma.so.5": "liblzma5_5.6.1+really5.4.5-1_amd64.deb",
    "libz.so.1": "zlib1g_1.3.dfsg-3.1ubuntu2_amd64.deb",
    "libchromaprint.so.1": "libchromaprint1_1.5.1-5_amd64.deb",
    "libdouble-conversion.so.3": "libdouble-conversion3_3.3.0-1build1_amd64.deb",
    "libgme.so.0": "libgme0_0.6.3-7build1_amd64.deb",
    "libb2.so.1": "libb2-1_0.98.1-1.1build1_amd64.deb",
    "libbluray.so.2": "libbluray2_1.3.4-1build1_amd64.deb",
    "libgsm.so.1": "libgsm1_1.0.22-1build1_amd64.deb",
    "libopenmpt.so.0": "libopenmpt0t64_0.7.3-1.1build3_amd64.deb",
    "libsoxr.so.0": "libsoxr0_0.1.3-4build3_amd64.deb",
    "libudfread.so.0": "libudfread0_1.1.2-1build1_amd64.deb",
    "libva-drm.so.2": "libva-drm2_2.20.0-2build1_amd64.deb",
    "libva-x11.so.2": "libva-x11-2_2.20.0-2build1_amd64.deb",
    "libva.so.2": "libva2_2.20.0-2build1_amd64.deb",
    "libmd4c.so.0": "libmd4c0_0.4.8-1build1_amd64.deb",
    "libQt5Core.so.5": "libqt5core5t64_5.15.13+dfsg-1ubuntu1_amd64.deb",
    "libQt5Gui.so.5": "libqt5gui5t64_5.15.13+dfsg-1ubuntu1_amd64.deb",
    "libQt5Widgets.so.5": "libqt5widgets5t64_5.15.13+dfsg-1ubuntu1_amd64.deb",
    "libxvidcore.so.4": "libxvidcore4_1.3.7-1build1_amd64.deb",
    "libzvbi.so.0": "libzvbi0t64_0.2.42-2_amd64.deb",
}
DEB_INFO = {
    "libasound2t64_1.2.11-1build2_amd64.deb": ("pool/main/a/alsa-lib/libasound2t64_1.2.11-1build2_amd64.deb", "63026f6090af3dff1de8228830cb82a1abdc8bdac65704ae517bcd1f1332f6da9049f97042e36b69a05092ff12acafb08f6888539d333a2277cb33660d114182"),
    "libcairo2_1.18.0-3build1_amd64.deb": ("pool/main/c/cairo/libcairo2_1.18.0-3build1_amd64.deb", "0eb958a6d8342b0d5779bc45bdce8a982810bd722dc85d93b05f09dd668d5a53be5b60b7140e062868fd55cc205dbe62d8d1ed6aa6fb330b80e5fa438fe32542"),
    "libfontconfig1_2.15.0-1.1ubuntu2_amd64.deb": ("pool/main/f/fontconfig/libfontconfig1_2.15.0-1.1ubuntu2_amd64.deb", "b3e85fc48a721948a4d81f5faec2faa36d29ffad8b32fa0451dadc4b49bae52dd0db4677160dd0a9d88b3e4961f3ba536917c155b603cb40fae6c9edb755c4d4"),
    "libfreetype6_2.13.2+dfsg-1build3_amd64.deb": ("pool/main/f/freetype/libfreetype6_2.13.2+dfsg-1build3_amd64.deb", "08d3c7dd8f511de4d6f4fd61040b0cb490033fde40e1f500f0de047e3189f9da756a9e9f38f5e43f21069b5f5465103b9db4c3a0df94ac79c3d61ef4ba2fa477"),
    "libatomic1_14-20240412-0ubuntu1_amd64.deb": ("pool/main/g/gcc-14/libatomic1_14-20240412-0ubuntu1_amd64.deb", "45888af659830ee4dc56e3e17a25f2893348d160f99a3c441f7be05093771af9b55ad638a85bd399923486f7f0ad9beeb3d844db07647be752debe6363b76360"),
    "libglib2.0-0t64_2.80.0-6ubuntu1_amd64.deb": ("pool/main/g/glib2.0/libglib2.0-0t64_2.80.0-6ubuntu1_amd64.deb", "0a1e829d18b837235e81b174f8c89590821d3dd30ca96121f2b2fd537adcd8c56af2173c34268b8fbdf0a41337efb114670d84a56330f74c72d84524242bc7de"),
    "libgnutls30t64_3.8.3-1.1ubuntu3_amd64.deb": ("pool/main/g/gnutls28/libgnutls30t64_3.8.3-1.1ubuntu3_amd64.deb", "c6d51c124bcf86d1b2dac66cb1ba0b2fbb4fb985696e7b5d636960d35efad55078e80e296dad377f7bee0fdb2a039c7a1cbeb7bdcfcf91d206a0b5fc26131275"),
    "libicu74_74.2-1ubuntu3_amd64.deb": ("pool/main/i/icu/libicu74_74.2-1ubuntu3_amd64.deb", "6f8cc8bde9b4db3f757c60db9927d437e8e6e535f84102dd66f7f6129040d6375c2fa8b7ce93689b32cc96bd7c3e0ac85b5b38406ac7442ab3237a30842c730d"),
    "libgssapi-krb5-2_1.20.1-6ubuntu2_amd64.deb": ("pool/main/k/krb5/libgssapi-krb5-2_1.20.1-6ubuntu2_amd64.deb", "b87dabf06fd55fc559867fcde584d4dc6f26a3e886618616de6950b7f7b7d3ef2f22a7aa534cf3afb047f6836d55da1c2fcd8b948fa890f589d4de7c3524d155"),
    "libmp3lame0_3.100-6build1_amd64.deb": ("pool/main/l/lame/libmp3lame0_3.100-6build1_amd64.deb", "646d4431bcaad7653263dc5313c8a93d79f6285fefebfbc3478056489109d4b862cb27e63f8a7526a69c3a0fe2af1a9224a36a7d51d4de338898e7a5e3e386b0"),
    "liblz4-1_1.9.4-1build1_amd64.deb": ("pool/main/l/lz4/liblz4-1_1.9.4-1build1_amd64.deb", "073f5f9926a664233147391e6bfa2fc5189eb208efbb11690a50d22635b6d1a36e5f37fbfa826585c241a6b2436492154e4baee1f6f628570cdaefb0b5a61d3d"),
    "libbsd0_0.12.1-1build1_amd64.deb": ("pool/main/libb/libbsd/libbsd0_0.12.1-1build1_amd64.deb", "233a877ace69d3cfc42e1fd566c87df429d586722ce81cdbef0a69edaa39cced07bd40e7fdee0d23f88dc4b1a9289b13dd2e1ab62c83b2deb3028c6a81778647"),
    "libdrm2_2.4.120-2build1_amd64.deb": ("pool/main/libd/libdrm/libdrm2_2.4.120-2build1_amd64.deb", "3ec9cd03b88d00c6a4da09f9ab7193b59d09965e0c45ef96af41a3f17cd78e17b99aa6f2dd56d2b222b970c84d7fc665f66913a5782080507373c1f2443dcb02"),
    "libgcrypt20_1.10.3-2build1_amd64.deb": ("pool/main/libg/libgcrypt20/libgcrypt20_1.10.3-2build1_amd64.deb", "925c04be3fab1b8e205178bd7580f89f8e8a158545c2f36fbcd022b237356a877567947262d3f30bac741188e323cfde76f83b1dda3ca6cf3a40640c4113c50b"),
    "librsvg2-2_2.58.0+dfsg-1build1_amd64.deb": ("pool/main/libr/librsvg/librsvg2-2_2.58.0+dfsg-1build1_amd64.deb", "9b82ebe8affef229f1778aa9dd55ee8d172f50d30ad010a6e7e367214d23a35b3f13af95c3e19d104acd646882567f1c9a088d10ba53bb49ae185a04d28623e5"),
    "libtheora0_1.1.1+dfsg.1-16.1build3_amd64.deb": ("pool/main/libt/libtheora/libtheora0_1.1.1+dfsg.1-16.1build3_amd64.deb", "ed71b019459d99b5c896212e606ed3cd1b047ee09002d235509dfd7541b1efb5cc43680cf2ec1efbffd6ba32571e9cd76eb13ce3d1fb0f98933a6a1ea34695d6"),
    "libvdpau1_1.5-2build1_amd64.deb": ("pool/main/libv/libvdpau/libvdpau1_1.5-2build1_amd64.deb", "7c72ed47ebce0c362fae8439fe469a79c7d3efe530742487b7bdf611c21fd9c1eedbd07c3a3767868990f3e877fc297a8825bd3fea8e4157c10c21a522d0b945"),
    "libvorbis0a_1.3.7-1build3_amd64.deb": ("pool/main/libv/libvorbis/libvorbis0a_1.3.7-1build3_amd64.deb", "f687c417ababe4a48527e84b34f7058d95311df904624ee87473f7aa241ca74312b1cd3aad7149d4dcf0d25b134d579ea40a2c2e73587731f41fcc511e54f097"),
    "libvorbisenc2_1.3.7-1build3_amd64.deb": ("pool/main/libv/libvorbis/libvorbisenc2_1.3.7-1build3_amd64.deb", "fd8cb2f3f6b27628c515f6ed52659db8f01524c693b920dc0b159f80b009a7c20c2440210e6ee9a4333540aa841837dcc427eebee4de9c6afc31093d3c8ed7a8"),
    "libwebpmux3_1.3.2-0.4build3_amd64.deb": ("pool/main/libw/libwebp/libwebpmux3_1.3.2-0.4build3_amd64.deb", "470eac7b5720e6c220f0044af768c347e2886cf33e16889a7fa132aa3b54625138fda33dd220e02b2297afb9ff0fb6e2a1905d554d06851641490b089d71e738"),
    "libxcursor1_1.2.1-1build1_amd64.deb": ("pool/main/libx/libxcursor/libxcursor1_1.2.1-1build1_amd64.deb", "003282424be2d94f5a2790b992921b784abdf0c255963b4114bc0be0d3a991d0fc3d93ef662c5643d12458e46ad112a8609d2b77e02f473df638dde50eae8410"),
    "libxext6_1.3.4-1build2_amd64.deb": ("pool/main/libx/libxext/libxext6_1.3.4-1build2_amd64.deb", "3a01a7711f294d32d338eafb12c1e4c886e5f7496fbadd67bfc562f48e95fbe5b2a12e2df31a92e6800a977c2f841cfc354e800bcd4762c929c22c92c69cb4af"),
    "libxi6_1.8.1-1build1_amd64.deb": ("pool/main/libx/libxi/libxi6_1.8.1-1build1_amd64.deb", "40c9f1d2d6f43f10cb60d0225eb9212e2eea97595f5fd069170093a7a022e8300033703afbfa2cfaed4cab845d478ceb3bbc1acbb8a0446eaecb50b39eae9e32"),
    "libxinerama1_1.1.4-3build1_amd64.deb": ("pool/main/libx/libxinerama/libxinerama1_1.1.4-3build1_amd64.deb", "1d8156a14dee65736c76e3815a2520f27882d5efdc8c31fe5085291beb87c63a1882b8d312889a6a85dcdd4ffeb5869d0e30b8f12178c4a2748c4b7950b46960"),
    "libxkbcommon0_1.6.0-1build1_amd64.deb": ("pool/main/libx/libxkbcommon/libxkbcommon0_1.6.0-1build1_amd64.deb", "12e5f6db0cfea4454f49c9fa807a5dbb5d20b1896c9e745c97601fac17b6a47ce73fe0f0d7749d5577ecb5263e59fb6d22a4baabb81f0e577b0dc0e950c74834"),
    "libxml2_2.9.14+dfsg-1.3ubuntu3_amd64.deb": ("pool/main/libx/libxml2/libxml2_2.9.14+dfsg-1.3ubuntu3_amd64.deb", "3bcef2a2371a276fc3c5cb087f47185c2282ca7df2ef509893d735edd0319ae66039eab9bfe5f19ea97232e0372b6e5bff0f713ed2c42a558d2cb71be3ab3002"),
    "libxrandr2_1.5.2-2build1_amd64.deb": ("pool/main/libx/libxrandr/libxrandr2_1.5.2-2build1_amd64.deb", "b41f7ac604cf2e29682d48a23d11be84a5406beda7e4bd538bad9ad10153e86aa18fc7561dc9d18e2f92844eaaf92d0fe2577fc4a9cb86f73bfc659615e58c59"),
    "libxss1_1.2.3-1build3_amd64.deb": ("pool/main/libx/libxss/libxss1_1.2.3-1build3_amd64.deb", "1483cb1717bfb2ae7dc20b109cd22af52cc743530b34ff7fc7bff8cefd2f4b3ceee2ec2c292c7d0fe47b5388663f175d9ca27662af9703dd1ab7941234a6b1da"),
    "libxxf86vm1_1.1.4-1build4_amd64.deb": ("pool/main/libx/libxxf86vm/libxxf86vm1_1.1.4-1build4_amd64.deb", "a6b84e7733fcff81cce8a113ed4561f30ed764f78a79b1c7dfcc3b89b3d8010b9ee0cdc82ea73a74afe94fc63e95d5d37b8ef607e991bb0e4de6283ad07c18d3"),
    "libnuma1_2.0.18-1build1_amd64.deb": ("pool/main/n/numactl/libnuma1_2.0.18-1build1_amd64.deb", "9079b71736eab91c6462b633b925a80f0cb8a0925eeba979946620fe9cef6754ec97e35f464a765c042ceee32cac1b36ed9cca946caffc30197d69121da5f09a"),
    "libopenjp2-7_2.5.0-2build3_amd64.deb": ("pool/main/o/openjpeg2/libopenjp2-7_2.5.0-2build3_amd64.deb", "ff645440c5ed60e9b4babe53338afb4f429badbb31d8b2d209437128e5955908de1540b3d0856619bb1a009b39fe262f9730c74f6de8fab50225606035fac3fc"),
    "libopus0_1.4-1build1_amd64.deb": ("pool/main/o/opus/libopus0_1.4-1build1_amd64.deb", "d269c0b2cd9c34db4c2ce3c3767618771950420c8e01a7db802dd410820ccaeeed6032d3e2f5190feb61a89a40539125fd8a888445dd2a7da7a411388f42909b"),
    "libpcre2-16-0_10.42-4ubuntu2_amd64.deb": ("pool/main/p/pcre2/libpcre2-16-0_10.42-4ubuntu2_amd64.deb", "c258e82d17ebb8f10ba2d94e49be0814496fa56019ef7d3d8ab8fa0f7809618c67b77b19c18c13bfa5abe1c14f74750b76df38c5fdbc70add8dea5ed037f3ca4"),
    "libpulse0_16.1+dfsg1-2ubuntu10_amd64.deb": ("pool/main/p/pulseaudio/libpulse0_16.1+dfsg1-2ubuntu10_amd64.deb", "e47647766877e46ec7ee5e06e00745a6add8dbeb48bbf8195a591a15ee5d78d8b79956c25208a8c999aaaff023381d9fa5f682034c6242d57c331e7898774321"),
    "libsnappy1v5_1.1.10-1build1_amd64.deb": ("pool/main/s/snappy/libsnappy1v5_1.1.10-1build1_amd64.deb", "fba7984cb12b0412391eb96d6c3fc3017d4a534a3d55f2eea3954e50fc2ad014f10c5bf27dcda4ce7a3738ff2d3e9b332a7581729ac386729b3f2b291a462651"),
    "libspeex1_1.2.1-2ubuntu2_amd64.deb": ("pool/main/s/speex/libspeex1_1.2.1-2ubuntu2_amd64.deb", "38608e6544f78ea7df2d3232e77aca27d32bed4f03313bf326cb7535227364878dbca6c45f6925f5fb5fd9654f35ca281d6f6fe79ad9ff4a8d156e655108d258"),
    "libtwolame0_0.4.0-2build3_amd64.deb": ("pool/main/t/twolame/libtwolame0_0.4.0-2build3_amd64.deb", "73b67a5d35c95b56dbd6caf756956c51529dfeb6783abf65de6accceed801ee9576367d153420c006b16883a27c08089b77a7d525dc04a7b9b8ea2c5b102e8c4"),
    "libwavpack1_5.6.0-1build1_amd64.deb": ("pool/main/w/wavpack/libwavpack1_5.6.0-1build1_amd64.deb", "975a243fcd6c6ac4d38ea742831debbce27121943db73f402a855fca25b36c0f3a5248ec67133291c9cecc8c14beca2de9af82f0793d4b9004b4cfba0b620958"),
    "libwayland-client0_1.22.0-2.1build1_amd64.deb": ("pool/main/w/wayland/libwayland-client0_1.22.0-2.1build1_amd64.deb", "b4646c67e48e8a4663f97a8a2b74941fd2905789eeb9b06e699a74b203c65bf142345a157648e46fd1c5efdc9b5c44103ba451b4f181a97b863a26427454839e"),
    "libwayland-cursor0_1.22.0-2.1build1_amd64.deb": ("pool/main/w/wayland/libwayland-cursor0_1.22.0-2.1build1_amd64.deb", "8c017a188cbf9379ba86722ee06eb32a48f04c64b45036564af16d4f505934a85a4a055e10accb3d2d81b2b8e5c808944bf9f5306f42d6e2247ba89c8f8715d0"),
    "libwayland-egl1_1.22.0-2.1build1_amd64.deb": ("pool/main/w/wayland/libwayland-egl1_1.22.0-2.1build1_amd64.deb", "8ba7c1c86556e2ad768b1baf6cc7cffb6f9afbd1effe95a66be4a4edf3d56bcf386155d180cdc145948ee988ecb696f417bd9e759fd79484a4aa91715f4e7a04"),
    "liblzma5_5.6.1+really5.4.5-1_amd64.deb": ("pool/main/x/xz-utils/liblzma5_5.6.1+really5.4.5-1_amd64.deb", "457781041ab9605c60ee7982a04ed11c1bfc51a47ffea1f7fe11819ccce83c4e4c0613ec98095c47ddf938bb1f278c2917a88d8c1f894dafd3da4c79017bfc52"),
    "zlib1g_1.3.dfsg-3.1ubuntu2_amd64.deb": ("pool/main/z/zlib/zlib1g_1.3.dfsg-3.1ubuntu2_amd64.deb", "367189ce7e2fb0b6a461d7d808574df134e3ba735403ce246a418a6d0d7b93a2451d32aa4127efcec26f9cb4f549d6aa944367ada6ce6f0e4235a48fc74d6a8e"),
    "libchromaprint1_1.5.1-5_amd64.deb": ("pool/universe/c/chromaprint/libchromaprint1_1.5.1-5_amd64.deb", "9c8908fcc11917ed199901f789461b4f97ccaa246742f7ab3fe39103685e7ba1c0c12d25f65188c2b675a0d89d58a3f27a77aa60c330964c6abc5d2870ff870b"),
    "libdouble-conversion3_3.3.0-1build1_amd64.deb": ("pool/universe/d/double-conversion/libdouble-conversion3_3.3.0-1build1_amd64.deb", "634bd188a2e3547d9d326ce4312550b696c0b7f72131e5cddec09dd5008de3e90dea81048f9bf354eae53e9411bca18b37e609308100af3e263e940893b2bca5"),
    "libgme0_0.6.3-7build1_amd64.deb": ("pool/universe/g/game-music-emu/libgme0_0.6.3-7build1_amd64.deb", "7fa96bc63ddc9d162d92907aa351f1160df95fb6bc96801d532563ed68b77a9d950284e9f71533e4284958963581f550447463cec366e9d1616656081254bf4f"),
    "libb2-1_0.98.1-1.1build1_amd64.deb": ("pool/universe/libb/libb2/libb2-1_0.98.1-1.1build1_amd64.deb", "9df6a50dc6643c9f85fb6c07b62719d1a327e702a88fbfff8600dc661f4a911dcd06c8f98cad6d1edf73a87688409f4e2ad057f7e0bc3221805ad8f39b18142e"),
    "libbluray2_1.3.4-1build1_amd64.deb": ("pool/universe/libb/libbluray/libbluray2_1.3.4-1build1_amd64.deb", "43aa55b2d6a25546b9db11d7f5f209682ec29df28778dec4b5932db2b1522557cea7cc0e9cf297ab1b190289d76d08bc76f361d2a2788d0b50614507439b694a"),
    "libgsm1_1.0.22-1build1_amd64.deb": ("pool/universe/libg/libgsm/libgsm1_1.0.22-1build1_amd64.deb", "9b2951f9d138f0b36db8418f65b293ca6b67f4034c0a219285b14bce13703794f5b0a6b74f83063f3f82739974a8bf0ac4c533af461d340d7d3afd12dd935890"),
    "libopenmpt0t64_0.7.3-1.1build3_amd64.deb": ("pool/universe/libo/libopenmpt/libopenmpt0t64_0.7.3-1.1build3_amd64.deb", "34a309e20df9921dd0e0b160b34d8bc1b3416a27f22b6d4c624aa6a4bfb057845bcefccdb35d2afa2ec1e4ae25febdb0586e68e840d7ad987b6418e90c9839df"),
    "libsoxr0_0.1.3-4build3_amd64.deb": ("pool/universe/libs/libsoxr/libsoxr0_0.1.3-4build3_amd64.deb", "5415c760963f3894d9bfcb93553de1eb99bb5f706da09acf827a675245ba31bba7493ec20933bb380c39c05d4df51913d0e7db41aad50f746a9f3336287c1886"),
    "libudfread0_1.1.2-1build1_amd64.deb": ("pool/universe/libu/libudfread/libudfread0_1.1.2-1build1_amd64.deb", "f70f54991046f3c53e3e2c41376519e21f561f5742903b1612bcf322bf3d12651332c49c0c88c22f45da043125fcaaeed5a96c6cace2185bf0981f12a468a4f0"),
    "libva-drm2_2.20.0-2build1_amd64.deb": ("pool/universe/libv/libva/libva-drm2_2.20.0-2build1_amd64.deb", "fe6f5988a133067a69da72632750305db395b23e2d2a1b211aab79f2a1648b417535c033f4b2afbf88fa5579ab7e7f9502f481325a8e0dfbaba29686f7ee135d"),
    "libva-x11-2_2.20.0-2build1_amd64.deb": ("pool/universe/libv/libva/libva-x11-2_2.20.0-2build1_amd64.deb", "666145272cc5f18becb0104b39a3739d7fe5623a128b217af8b78137b8c49a9a3d011f4fdf1172883059a9b9bd85278311a8717a900101de8cdb990879ff85e0"),
    "libva2_2.20.0-2build1_amd64.deb": ("pool/universe/libv/libva/libva2_2.20.0-2build1_amd64.deb", "3ee92c2a969bfaa109f0533d1721a4f0a3eba8adc4e095994968273dfb4acc4b9bd36ef68a4359e9050d3334096c88b58f8e05c06b683488e5e9bb3c9041cb99"),
    "libmd4c0_0.4.8-1build1_amd64.deb": ("pool/universe/m/md4c/libmd4c0_0.4.8-1build1_amd64.deb", "4b42ad033d7149f56753a0d783c8c305b05d978e578c70d0ef5101bb24ddf0f24739e6732a174553eafe944a2cf7b81e0f5eb86df20c9d56b5cc0403f9e394b4"),
    "libqt5core5t64_5.15.13+dfsg-1ubuntu1_amd64.deb": ("pool/universe/q/qtbase-opensource-src/libqt5core5t64_5.15.13+dfsg-1ubuntu1_amd64.deb", "78ab7d65714b6953735ad64a86a34299a1f968d16dfaef6c6616e2a3686f448943bb197a46a753c7e356d9547a72c81848b43ff9c7489c86d6b91ebf1016b695"),
    "libqt5gui5t64_5.15.13+dfsg-1ubuntu1_amd64.deb": ("pool/universe/q/qtbase-opensource-src/libqt5gui5t64_5.15.13+dfsg-1ubuntu1_amd64.deb", "3c30a42e1890f17db230762abff4c17961e094fa4c04e6f0aa102cc0d2c5f0090a169704352a5a658d26e524ad50c362e54bd3df02fc8f4c1db87e4334573eb0"),
    "libqt5widgets5t64_5.15.13+dfsg-1ubuntu1_amd64.deb": ("pool/universe/q/qtbase-opensource-src/libqt5widgets5t64_5.15.13+dfsg-1ubuntu1_amd64.deb", "21b8c0579309d1685a6f3b6a94ff4c179793422fe154ee3fabd13d2d47400c64484fa9eec659eb946e9c987a43f7bd3bc19e02259cf3db0f8ec9183f060a5756"),
    "libxvidcore4_1.3.7-1build1_amd64.deb": ("pool/universe/x/xvidcore/libxvidcore4_1.3.7-1build1_amd64.deb", "cbf33ccf8cfe74555aa4c96a6be7d56966eb2dcedad72967b2b3ba2bf7f413a27829ce5070cd2b69dc8b961678a17e9db54439e75dc8c57f4ab9264c528e999c"),
    "libzvbi0t64_0.2.42-2_amd64.deb": ("pool/universe/z/zvbi/libzvbi0t64_0.2.42-2_amd64.deb", "6316a03cbbd21ad79ed69f35cc094436eb4233b1b57d3dfab42e9689eac687ddb9458885f55aae5ecb8c9915dbb7dd712230ab8295aad854d3f05da7e2bca021"),
}


MASTERS = ["Morrowind.esm", "Tribunal.esm", "Bloodmoon.esm"]
ARCHIVES = ["Morrowind.bsa", "Tribunal.bsa", "Bloodmoon.bsa"]
KNOWN_CRC = {"morrowind.esm": (0x7B6AF5B9, 0x34282D67), "tribunal.esm": (0xF481F334, 0x211329EF), "bloodmoon.esm": (0x43DD2132, 0x9EB62F26)}

HOME = os.path.expanduser("~")
INSTALL = os.path.join(HOME, "Games", "TES3MP")          # parent of the TES3MP/ folder from the tarball
GAME = os.path.join(INSTALL, "TES3MP")
MODS = os.path.join(INSTALL, "mods")
# The game's settings live in the install's own folder, NOT in ~/.config/openmw: that one belongs to the player's own
# OpenMW (a newer version, often heavily modded), and sharing it broke both. The game is started with XDG_CONFIG_HOME
# pointing at OWN_CONFIG; see ensure_own_config().
SYSTEM_CONFIG = os.environ.get("XDG_CONFIG_HOME") or os.path.join(HOME, ".config")
OLD_CFG_DIR = os.path.join(SYSTEM_CONFIG, "openmw")
OWN_CONFIG = os.path.join(INSTALL, "config")
CFG_DIR = os.path.join(OWN_CONFIG, "openmw")
STATE = os.path.join(INSTALL, "launcher-state.json")
NAME_FILE = os.path.join(INSTALL, "player-name.txt")
NAMES_URL = "https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/names.json"
MADE_FILE = os.path.join(INSTALL, "new-names.txt")   # characters made from this PC (the server's list can lag a few minutes)
SCRIPT_URL = "https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/Morrowind-Multiplayer-Setup-Linux.py"
LOG = os.path.join(INSTALL, "launcher-log.txt")
UA = {"User-Agent": "TES3MP-Friend-Setup-Linux/1.0"}

# ---------------------------------------------------------------- small UI helpers (zenity if there, else terminal)
HAVE_ZENITY = shutil.which("zenity") is not None and bool(os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"))
TTY = sys.stdin.isatty()


def log(msg):
    line = time.strftime("%H:%M:%S ") + msg
    print(line, flush=True)
    try:
        os.makedirs(INSTALL, exist_ok=True)
        with open(LOG, "a") as f:
            f.write(line + "\n")
    except OSError:
        pass


def zen(*args):
    try:
        r = subprocess.run(["zenity", "--title=Morrowind Multiplayer", *args], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        return r.returncode, r.stdout.strip()
    except OSError:
        return 1, ""


def info(msg):
    print("\n" + msg + "\n", flush=True)
    if HAVE_ZENITY and not TTY:
        zen("--info", "--width=460", "--text=" + msg)


def error(msg):
    print("\nERROR: " + msg + "\n", file=sys.stderr, flush=True)
    if HAVE_ZENITY:
        zen("--error", "--width=460", "--text=" + msg)


def ask_yes(msg, yes="Yes", no="No"):
    if HAVE_ZENITY:
        return zen("--question", "--width=460", "--ok-label=" + yes, "--cancel-label=" + no, "--text=" + msg)[0] == 0
    if TTY:
        return input(msg + " [y/n] ").strip().lower().startswith("y")
    return True


def ask_text(msg, hidden=False, default=""):
    if HAVE_ZENITY:
        args = ["--entry", "--width=460", "--text=" + msg]
        if hidden:
            args.append("--hide-text")
        if default:
            args.append("--entry-text=" + default)
        code, out = zen(*args)
        return out if code == 0 else None
    if TTY:
        if hidden:
            import getpass
            return getpass.getpass(msg + " ")
        v = input(msg + (" [" + default + "]" if default else "") + " ").strip()
        return v or default
    return default or None


def pick_folder(msg):
    if HAVE_ZENITY:
        code, out = zen("--file-selection", "--directory", "--title=" + msg)
        return out if code == 0 else None
    return ask_text(msg + "\nType the full path:")


def choose(msg, options, default=0):
    """options: list of strings. Returns index or None."""
    if len(options) == 1:
        return 0
    if HAVE_ZENITY:
        args = ["--list", "--radiolist", "--width=520", "--height=300", "--text=" + msg, "--column=", "--column=Choice"]
        for i, o in enumerate(options):
            args += ["TRUE" if i == default else "FALSE", o]
        code, out = zen(*args)
        if code != 0:
            return None
        return options.index(out) if out in options else default
    if TTY:
        print(msg)
        for i, o in enumerate(options):
            print("  %d) %s" % (i + 1, o))
        v = input("Pick a number [%d]: " % (default + 1)).strip()
        try:
            return int(v) - 1 if v else default
        except ValueError:
            return default
    return default


# ---------------------------------------------------------------- downloads
def sha256_of(path, algo="sha256"):
    h = hashlib.new(algo)
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def download(url, dest, label="", expect_size=0):
    tmp = dest + ".part"
    req = urllib.request.Request(url, headers=UA)
    with urllib.request.urlopen(req, timeout=60) as r, open(tmp, "wb") as out:
        total = int(r.headers.get("Content-Length") or expect_size or 0)
        done, last = 0, 0
        while True:
            b = r.read(1 << 16)
            if not b:
                break
            out.write(b)
            done += len(b)
            if time.time() - last > 1:
                last = time.time()
                pct = " (%d%%)" % (done * 100 // total) if total else ""
                print("\r  %s %.1f MB%s   " % (label, done / 1048576, pct), end="", flush=True)
    print("\r  %s %.1f MB done.          " % (label, done / 1048576), flush=True)
    os.replace(tmp, dest)


def fetch_text(url):
    sep = "&" if "?" in url else "?"
    req = urllib.request.Request(url + sep + "t=%d" % time.time(), headers=dict(UA, **{"Cache-Control": "no-cache"}))
    with urllib.request.urlopen(req, timeout=20) as r:
        return r.read().decode("utf-8")


# ---------------------------------------------------------------- config file helpers
def cfg_path(p):
    """OpenMW 0.47 reads paths quoted, with & as the escape character."""
    return '"' + p.replace("&", "&&").replace('"', '&"') + '"'


def merge_ini(path, values):
    """Set key = value inside [Section]s of an OpenMW settings.cfg-style file, keeping everything else."""
    lines = open(path).read().splitlines() if os.path.exists(path) else []
    done, section, ends = set(), None, {}
    for i, raw in enumerate(lines):
        t = raw.strip()
        if t.startswith("[") and t.endswith("]"):
            section = t[1:-1].strip()
            ends[section.lower()] = i + 1
            continue
        if section is None:
            continue
        if t:
            ends[section.lower()] = i + 1
        if "=" not in t or t.startswith("#"):
            continue
        key = t.split("=", 1)[0].strip()
        for sec, kv in values.items():
            if sec.lower() == section.lower():
                for k in kv:
                    if k.lower() == key.lower():
                        lines[i] = "%s = %s" % (k, kv[k])
                        done.add((sec.lower(), k.lower()))
    for sec, kv in values.items():
        missing = ["%s = %s" % (k, v) for k, v in kv.items() if (sec.lower(), k.lower()) not in done]
        if not missing:
            continue
        if sec.lower() in ends:
            at = ends[sec.lower()]
            lines[at:at] = missing
            for s in ends:
                if s != sec.lower() and ends[s] >= at:
                    ends[s] += len(missing)
            ends[sec.lower()] = at + len(missing)
        else:
            if lines and lines[-1].strip():
                lines.append("")
            lines.append("[%s]" % sec)
            lines += missing
            ends[sec.lower()] = len(lines)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def write_client_cfg(address=None, port=None, password=None):
    """tes3mp reads tes3mp-client.cfg from ~/.config/openmw if it exists, else the one in the game folder."""
    targets = [os.path.join(GAME, "tes3mp-client-default.cfg")]
    home_cfg = os.path.join(CFG_DIR, "tes3mp-client.cfg")
    if os.path.exists(home_cfg):
        targets.append(home_cfg)
    vals = {}
    if address is not None:
        vals["destinationAddress"] = address
    if port is not None:
        vals["port"] = str(port)
    if password is not None:
        vals["password"] = password
    for t in targets:
        if os.path.exists(t):
            merge_ini(t, {"General": vals})


def graphics_values(preset="medium"):
    v = {
        "Shaders": {k: "true" for k in ["force shaders", "force per pixel lighting", "auto use object normal maps",
                                         "auto use object specular maps", "auto use terrain normal maps",
                                         "auto use terrain specular maps", "apply lighting to environment maps",
                                         "radial fog", "antialias alpha test"]},
        "Terrain": {"distant terrain": "true", "object paging": "true"},
        "Fog": {"use distant fog": "true"},
        "General": {"anisotropy": "16", "texture mipmap": "linear"},
        "Water": {"shader": "true"},
        "Camera": {}, "Video": {}, "Shadows": {},
    }
    v["Shaders"]["clamp lighting"] = "false"
    if preset != "fast":
        v["Shaders"]["lighting method"] = "shaders"
    if preset == "high":
        v["Camera"]["viewing distance"] = "24576"
        v["Video"].update({"antialiasing": "2", "vsync": "true"})
        v["Water"].update({"refraction": "true", "reflection detail": "3"})
        v["Shadows"].update({k: "true" for k in ["enable shadows", "actor shadows", "player shadows", "terrain shadows", "object shadows"]})
        v["Shadows"].update({"enable indoor shadows": "false", "shadow map resolution": "2048", "maximum shadow map distance": "8192"})
    elif preset == "fast":
        # for a slow PC: the plain game's own rendering. No shaders at all, no shadows, normal view distance.
        for k in v["Shaders"]:
            v["Shaders"][k] = "false"
        v["Shaders"]["clamp lighting"] = "true"
        v["Camera"]["viewing distance"] = "7168"
        v["Video"]["antialiasing"] = "0"
        v["General"]["anisotropy"] = "4"
        v["Water"].update({"shader": "false", "refraction": "false", "reflection detail": "0"})
        v["Terrain"]["distant terrain"] = "false"
        v["Fog"]["use distant fog"] = "false"
        v["Shadows"].update({k: "false" for k in ["enable shadows", "actor shadows", "player shadows", "terrain shadows", "object shadows", "enable indoor shadows"]})
    elif preset == "low":
        v["Camera"]["viewing distance"] = "7168"
        v["Video"]["antialiasing"] = "0"
        v["Water"].update({"refraction": "false", "reflection detail": "1"})
        v["Terrain"]["distant terrain"] = "false"
        v["Shadows"].update({k: "false" for k in ["enable shadows", "actor shadows", "player shadows", "terrain shadows", "object shadows", "enable indoor shadows"]})
    else:
        v["Camera"]["viewing distance"] = "14336"
        v["Video"]["antialiasing"] = "2"
        v["Water"].update({"refraction": "false", "reflection detail": "2"})
        v["Shadows"].update({"enable shadows": "true", "actor shadows": "true", "player shadows": "true",
                             "terrain shadows": "false", "object shadows": "false", "enable indoor shadows": "false",
                             "shadow map resolution": "1024", "maximum shadow map distance": "4096"})
    return v


def link_system_config():
    """everything else in ~/.config (sound, fonts, ...) is reached through links, so only openmw is separate"""
    os.makedirs(OWN_CONFIG, exist_ok=True)
    try:
        names = os.listdir(SYSTEM_CONFIG)
    except OSError:
        return
    for n in names:
        dst = os.path.join(OWN_CONFIG, n)
        if n == "openmw" or os.path.lexists(dst):
            continue
        try:
            os.symlink(os.path.join(SYSTEM_CONFIG, n), dst)
        except OSError:
            pass


def ensure_own_config():
    """One time: move this game's settings out of ~/.config/openmw into the install's own folder. ~/.config/openmw is
    left exactly as it is. If it holds only what this launcher wrote, it is copied over whole. If the player's own
    OpenMW mods are in it (groundcover lines, other data folders), a clean openmw.cfg and settings.cfg are built."""
    own = os.path.join(CFG_DIR, "openmw.cfg")
    if os.path.exists(own):
        return
    old = os.path.join(OLD_CFG_DIR, "openmw.cfg")
    if not os.path.exists(old):
        return                                             # nothing to move: setup hasn't run
    os.makedirs(CFG_DIR, exist_ok=True)
    st = load_json(STATE, {})
    mods_mark = cfg_path(MODS).rstrip('"')
    fallbacks, morrowind, foreign = [], [], False
    for line in open(old, errors="replace").read().splitlines():
        k = line.split("=", 1)[0].strip().lower()
        v = line.split("=", 1)[1].strip() if "=" in line else ""
        if k == "fallback":
            fallbacks.append(line)
        elif k == "groundcover":
            foreign = True
        elif k == "data" and mods_mark not in line:
            d = v.strip('"').replace("&&", "&")
            if find_ci(d, "Morrowind.esm"):
                morrowind.append(d)
            else:
                foreign = True
    for n in ("input_v3.xml", "tes3mp-client.cfg"):
        if os.path.exists(os.path.join(OLD_CFG_DIR, n)):
            shutil.copy2(os.path.join(OLD_CFG_DIR, n), os.path.join(CFG_DIR, n))
    old_settings = os.path.join(OLD_CFG_DIR, "settings.cfg")
    if not foreign:
        if os.path.exists(old_settings):
            shutil.copy2(old_settings, os.path.join(CFG_DIR, "settings.cfg"))
        shutil.copy2(old, own)
        log("Moved the game's settings to " + CFG_DIR)
        return
    df = st.get("data") if st.get("data") and os.path.isdir(st.get("data")) else (morrowind[0] if morrowind else None)
    if not df:
        raise RuntimeError("Couldn't find your Morrowind folder in the old settings. Run the setup again.")
    enc = st.get("encoding") or "win1252"
    # screen and menu size from the old settings, everything else fresh
    sv = graphics_values(load_json(os.path.join(MODS, ".state.json"), {}).get("graphicsOwn") or "medium")
    want = {"video": ("resolution x", "resolution y", "fullscreen", "window border", "screen"), "gui": ("scaling factor",)}
    section = None
    if os.path.exists(old_settings):
        for line in open(old_settings, errors="replace").read().splitlines():
            t = line.strip()
            if t.startswith("[") and t.endswith("]"):
                section = t[1:-1].strip()
            elif section and "=" in t and not t.startswith("#"):
                k, v = [x.strip() for x in t.split("=", 1)]
                if k.lower() in want.get(section.lower(), ()):
                    sv.setdefault("Video" if section.lower() == "video" else "GUI", {})[k.lower()] = v
    merge_ini(os.path.join(CFG_DIR, "settings.cfg"), sv)
    with open(own + ".tmp", "w") as f:
        f.write("\n".join(fallbacks + ["# Morrowind Multiplayer: Morrowind data", "data=" + cfg_path(df)]
                          + ["fallback-archive=" + a for a in ARCHIVES] + ["content=" + c for c in MASTERS]
                          + ["encoding=" + enc]) + "\n")
    os.replace(own + ".tmp", own)
    log("Your own OpenMW mods were mixed into this game's settings. Gave the game its own clean settings in " + CFG_DIR
        + " and left " + OLD_CFG_DIR + " alone.")


GRAPHICS = ("fast", "low", "medium", "high")


GRAPHICS_LABELS = ("Fast: for a slow PC. No fancy lighting, shadows or far view",
                   "Low: fancy lighting, no shadows, normal view",
                   "Medium: what setup chose. Shadows and a longer view",
                   "High: prettiest. Needs a strong graphics card")


GRAPHICS_OPTION = "Graphics: change how the game looks (pick Fast if it runs slowly)"


def pick_graphics():
    """a window (zenity, else kdialog, else the terminal) to pick a preset. Returns its name or None."""
    st = load_json(os.path.join(MODS, ".state.json"), {})
    now = st.get("graphicsOwn") or st.get("graphics") or "medium"
    default = GRAPHICS.index(now) if now in GRAPHICS else 2
    msg = "How should the game look? Pick Fast if it runs slowly.\nClose the game first if it is open."
    if not HAVE_ZENITY and shutil.which("kdialog") and (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
        args = ["kdialog", "--title", "Morrowind Multiplayer", "--radiolist", msg]
        for i, g in enumerate(GRAPHICS):
            args += [g, GRAPHICS_LABELS[i], "on" if i == default else "off"]
        try:
            r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        except OSError:
            return None
        out = r.stdout.strip()
        return out if r.returncode == 0 and out in GRAPHICS else None
    if not HAVE_ZENITY and not TTY:
        return None
    i = choose(msg, list(GRAPHICS_LABELS), default)
    return GRAPHICS[i] if i is not None and 0 <= i < len(GRAPHICS) else None


def set_graphics(preset):
    """the player's own graphics choice: python3 morrowind-multiplayer.py graphics [fast|low|medium|high]
    With no word it shows a picker: that is what the "Morrowind Multiplayer (Graphics)" menu entry runs."""
    if not preset:
        preset = pick_graphics()
        if preset is None:
            return 1
        shown = True
    else:
        shown = False
    if preset not in GRAPHICS:
        print("Pick one of: " + ", ".join(GRAPHICS) + ". For example:  graphics fast")
        print("fast = for a slow PC (no shaders or shadows), low, medium = what setup chose, high = prettiest.")
        return 1
    ensure_own_config()
    cfg = os.path.join(CFG_DIR, "settings.cfg")
    if os.path.exists(cfg):
        shutil.copy2(cfg, cfg + ".before-graphics")
    os.makedirs(CFG_DIR, exist_ok=True)
    merge_ini(cfg, graphics_values(preset))
    state = os.path.join(MODS, ".state.json")
    st = load_json(state, {})
    st["graphicsOwn"] = preset
    save_json(state, st)
    log("Graphics set to " + preset + " (player's own choice)")
    print("Graphics set to " + preset + ". Close the game first if it is open, then start it again.")
    if shown and not TTY:
        done = "Graphics set to " + preset + ". It takes effect the next time you start the game."
        if HAVE_ZENITY:
            zen("--info", "--width=460", "--text=" + done)
        elif shutil.which("kdialog"):
            subprocess.run(["kdialog", "--title", "Morrowind Multiplayer", "--msgbox", done], stderr=subprocess.DEVNULL)
    return 0


# ---------------------------------------------------------------- finding Morrowind
def find_ci(folder, name):
    """Case-insensitive file lookup (Linux file names are case-sensitive)."""
    try:
        for n in os.listdir(folder):
            if n.lower() == name.lower():
                return os.path.join(folder, n)
    except OSError:
        pass
    return None


def normalize_game_dir(p):
    if not p:
        return None
    p = os.path.expanduser(p.strip().strip('"').rstrip("/"))
    if os.path.isdir(p) and find_ci(p, "Morrowind.esm") and os.path.basename(p).lower() == "data files":
        return os.path.dirname(p)
    df = find_ci(p, "Data Files") if os.path.isdir(p) else None
    if df and find_ci(df, "Morrowind.esm"):
        return p
    return None


def data_files(game):
    return find_ci(game, "Data Files")


def steam_roots():
    roots = [os.path.join(HOME, x) for x in [
        ".steam/steam", ".steam/root", ".local/share/Steam",
        "snap/steam/common/.local/share/Steam", "snap/steam/common/.steam/steam",
        ".var/app/com.valvesoftware.Steam/.local/share/Steam", ".var/app/com.valvesoftware.Steam/data/Steam"]]
    libs = []
    for r in roots:
        if not os.path.isdir(r):
            continue
        libs.append(r)
        vdf = os.path.join(r, "steamapps", "libraryfolders.vdf")
        if os.path.exists(vdf):
            try:
                libs += re.findall(r'"path"\s+"([^"]+)"', open(vdf, errors="ignore").read())
            except OSError:
                pass
    return libs


def search_data_files(root, max_depth=7, budget=None):
    """Find "Data Files" folders that hold Morrowind.esm under root (bounded walk, skips hidden caches)."""
    hits = []
    budget = budget if budget is not None else [40000]
    root = root.rstrip("/") or "/"
    base = root.count("/")
    skip = {"proc", "sys", "dev", "node_modules", "__pycache__", "shadercache", "compatdata-cache", "Trash", "windows"}
    for dirpath, dirnames, filenames in os.walk(root, onerror=lambda e: None, followlinks=False):
        budget[0] -= 1
        if budget[0] <= 0:
            break
        if os.path.basename(dirpath).lower() == "data files" and any(f.lower() == "morrowind.esm" for f in filenames):
            hits.append(os.path.dirname(dirpath))
            dirnames[:] = []
            continue
        if dirpath.count("/") - base >= max_depth:
            dirnames[:] = []
            continue
        dirnames[:] = [d for d in dirnames if d not in skip and not (d.startswith(".") and d not in (".wine", ".local", ".var", ".steam", "share", "data", "app"))]
    return hits


def find_morrowind():
    """Steam, GOG (Heroic/Lutris/Wine), Bottles, disc installs under Wine, and other drives."""
    cands = [os.path.join(lib, "steamapps", "common", "Morrowind") for lib in steam_roots()]
    cands += [os.path.join(HOME, "Games", x) for x in ["Morrowind", "Heroic/Morrowind", "Heroic/The Elder Scrolls III Morrowind GOTY",
                                                       "morrowind/drive_c/GOG Games/Morrowind"]]
    cands += [os.path.join(HOME, "GOG Games", "Morrowind")]
    for pfx in [os.path.join(HOME, ".wine")]:
        cands += [os.path.join(pfx, "drive_c", x) for x in [
            "GOG Games/Morrowind", "Program Files (x86)/Bethesda Softworks/Morrowind", "Program Files/Bethesda Softworks/Morrowind",
            "Program Files (x86)/GOG Galaxy/Games/Morrowind", "Program Files (x86)/Steam/steamapps/common/Morrowind"]]
    # wider, bounded search: launcher folders, Wine prefixes, other drives
    roots = [os.path.join(HOME, x) for x in [
        "Games", "GOG Games", ".wine", "Morrowind", ".local/share/lutris", ".local/share/bottles", ".local/share/Heroic",
        ".config/heroic", ".var/app/com.heroicgameslauncher.hgl", ".var/app/com.usebottles.bottles", ".var/app/net.lutris.Lutris",
        "Downloads", "Desktop"]]
    user = os.environ.get("USER") or os.path.basename(HOME)
    roots += ["/media/" + user, "/run/media/" + user, "/mnt", "/opt", "/games"]
    budget = [60000]
    for r in roots:
        if os.path.isdir(r):
            cands += search_data_files(r, budget=budget)
    seen, real = [], set()
    for c in cands:
        n = normalize_game_dir(c)
        if n and os.path.realpath(n) not in real:
            real.add(os.path.realpath(n))
            seen.append(n)
    # prefer folders that have all three masters
    seen.sort(key=lambda g: -sum(1 for m in MASTERS if find_ci(data_files(g), m)))
    return seen


def crc32_file(path):
    c = 0
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            c = zlib.crc32(b, c)
    return c & 0xFFFFFFFF


def detect_edition(game):
    df = data_files(game)
    hits = [0, 0]
    for m in MASTERS:
        p = find_ci(df, m)
        if not p:
            return "missing"
        c = crc32_file(p)
        k = KNOWN_CRC[m.lower()]
        hits[0] += c == k[0]
        hits[1] += c == k[1]
    return "English" if hits[0] == 3 else "Russian" if hits[1] == 3 else "unknown"


# ---------------------------------------------------------------- screens
def monitors():
    """[(name, width, height, primary)] in SDL's order: primary first, then the rest as xrandr lists them."""
    out = []
    try:
        txt = subprocess.run(["xrandr", "--query"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=10).stdout
        for line in txt.splitlines():
            m = re.match(r"^(\S+) connected( primary)?\s+(\d+)x(\d+)\+", line)
            if m:
                out.append((m.group(1), int(m.group(3)), int(m.group(4)), bool(m.group(2))))
    except (OSError, subprocess.SubprocessError):
        pass
    if out and not any(p for *_, p in out):
        out[0] = out[0][:3] + (True,)
    out.sort(key=lambda m: not m[3])
    return out


def suggested_scale(h):
    return 2.5 if h >= 2880 else 2.0 if h >= 2160 else 1.5 if h >= 1440 else 1.0


# ---------------------------------------------------------------- setup
def ensure_libs():
    """Fetch any library the game can't find from Ubuntu 24.04 into TES3MP/lib-extra (no sudo)."""
    def missing():
        env = dict(os.environ, LD_LIBRARY_PATH="./lib:./lib-extra")
        out = ""
        for exe in ["./tes3mp.x86_64", "./tes3mp-browser.x86_64"]:
            if os.path.exists(os.path.join(GAME, exe)):
                out += subprocess.run(["ldd", exe], cwd=GAME, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).stdout
        return sorted(set(re.findall(r"^\s*(\S+) => not found", out, re.M)))
    miss = missing()
    if not miss:
        log("All system libraries are present.")
        return
    log("Your system is missing: " + ", ".join(miss) + ". Fetching them from Ubuntu 24.04 (no sudo needed)...")
    extra = os.path.join(GAME, "lib-extra")
    os.makedirs(extra, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="mm-debs-")
    fetched = set()
    try:
        for _ in range(6):  # a fetched library can need another one; repeat until nothing new
            todo = sorted(set(SONAME_DEBS[m] for m in miss if m in SONAME_DEBS) - fetched)
            if not todo:
                break
            for name in todo:
                fetched.add(name)
                path, sha512 = DEB_INFO[name]
                deb = os.path.join(tmp, name)
                download(U + path.replace("+", "%2b"), deb, name)
                if sha256_of(deb, "sha512") != sha512:
                    raise RuntimeError("Download of %s was damaged." % name)
                unpack = os.path.join(tmp, name + ".d")
                os.makedirs(unpack, exist_ok=True)
                if shutil.which("dpkg-deb"):
                    subprocess.run(["dpkg-deb", "-x", deb, unpack], check=True)
                else:  # non-Debian distros: a .deb is an ar archive holding data.tar.*
                    subprocess.run("ar p '%s' $(ar t '%s' | grep '^data.tar') | tar -x --auto-compress -C '%s' -f - 2>/dev/null || "
                                   "(cd '%s' && ar x '%s' && tar -xf data.tar.* )" % (deb, deb, unpack, unpack, deb), shell=True, check=True)
                for root, _, files in os.walk(unpack):
                    for f in files:
                        if ".so" in f:
                            src = os.path.join(root, f)
                            dst = os.path.join(extra, f)
                            if os.path.lexists(dst):
                                os.remove(dst)
                            if os.path.islink(src):
                                os.symlink(os.readlink(src), dst)
                            else:
                                shutil.copy2(src, dst)
            miss = missing()
            if not miss:
                break
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    still = missing()
    if still:
        log("WARNING: still missing " + ", ".join(still) + ". The game may not start. Send this message to the host.")
    else:
        log("Libraries OK.")


def setup():
    print("=== Morrowind Multiplayer setup (TES3MP 0.8.1) ===\n")
    # 1) Morrowind
    log("Looking for Morrowind (Steam, GOG, disc, Wine, other drives)...")
    found = [] if os.environ.get("MM_FORCE_PICK") else find_morrowind()
    game = None
    if len(found) == 1:
        game = found[0]
    elif len(found) > 1:
        i = choose("Found more than one Morrowind. Which one?", found + ["None of these, let me pick the folder"])
        game = found[i] if i is not None and i < len(found) else None
    if game:
        log("Found Morrowind: " + game)
    else:
        info("Couldn't find Morrowind automatically. That's fine for GOG, disc or other copies.\n\n"
             "Next, pick the Morrowind folder: the one that contains a folder called \"Data Files\" "
             "(you can also pick \"Data Files\" itself).\n\n"
             "Common places: GOG/Heroic: ~/Games/Heroic/...  Wine/disc: ~/.wine/drive_c/Program Files (x86)/Bethesda Softworks/Morrowind\n"
             "Copied from a Windows PC: wherever you put the folder.")
    while not game:
        p = pick_folder("Pick your Morrowind folder (it contains \"Data Files\")")
        if p is None:
            error("Setup needs your own copy of Morrowind (with Tribunal and Bloodmoon), from Steam, GOG, or disc. Install it, then run setup again.")
            return 1
        game = normalize_game_dir(p)
        if not game:
            error("That folder doesn't contain \"Data Files/Morrowind.esm\". Try again.\n(Tip: in the picker, press Ctrl+H to show hidden folders like .wine)")
    df = data_files(game)
    miss = [f for f in MASTERS + ARCHIVES if not find_ci(df, f)]
    if miss:
        error("Morrowind is missing: " + ", ".join(miss) + ".\nYou need the Game of the Year edition (with Tribunal and Bloodmoon).")
        return 1
    ed = detect_edition(game)
    log("Edition: " + ed)
    if ed == "unknown" and not ask_yes("Your Morrowind files aren't the English or Russian Game of the Year version, so the server will probably refuse you. Continue anyway?"):
        return 1

    # 2) screen
    mons = monitors()
    mon = None
    if mons:
        labels = ["%s  %dx%d%s" % (n, w, h, "  (main)" if p else "") for n, w, h, p in mons]
        i = choose("Which screen will you play on?", labels)
        mon = (mons[i if i is not None else 0], i if i is not None else 0)
    else:
        log("Couldn't read your screens; the game will pick its own size (change it in Options > Video).")

    # 3) password
    pw = os.environ.get("MM_PASSWORD")
    while not pw:
        pw = ask_text("Type the server password (ask whoever sent you this):", hidden=True)
        if pw is None:
            error("Setup needs the server password. Ask the host, then run setup again.")
            return 1
        pw = pw.strip()

    # 4) TES3MP
    os.makedirs(INSTALL, exist_ok=True)
    tarball = os.path.join(INSTALL, "tes3mp-0.8.1-linux.tar.gz")
    if not (os.path.exists(tarball) and sha256_of(tarball) == TES3MP_SHA256):
        log("Downloading TES3MP 0.8.1 (about 58 MB)...")
        download(TES3MP_URL, tarball, "TES3MP")
        if sha256_of(tarball) != TES3MP_SHA256:
            os.remove(tarball)
            error("The TES3MP download was damaged. Run setup again.")
            return 1
    log("Unpacking...")
    with tarfile.open(tarball) as t:
        root = os.path.realpath(INSTALL)
        members = [m for m in t.getmembers() if os.path.realpath(os.path.join(INSTALL, m.name)).startswith(root + os.sep)]
        t.extractall(INSTALL, members=members)
    os.remove(tarball)
    if not os.path.exists(os.path.join(GAME, "tes3mp.x86_64")):
        error("Unpacking failed (tes3mp.x86_64 missing).")
        return 1
    ensure_libs()

    # 5) openmw.cfg
    os.makedirs(CFG_DIR, exist_ok=True)
    cfg = os.path.join(CFG_DIR, "openmw.cfg")
    if os.path.exists(cfg):
        bak = cfg + time.strftime(".backup-%Y%m%d-%H%M%S")
        shutil.copy2(cfg, bak)
        log("Backed up your existing openmw.cfg to " + bak)
    keep = []
    if os.path.exists(cfg):
        for line in open(cfg).read().splitlines():
            k = line.split("=", 1)[0].strip().lower()
            if k in ("data", "data-local", "content", "fallback-archive", "encoding") or line.startswith("# Morrowind Multiplayer"):
                continue
            keep.append(line)
    enc = "win1251" if ed == "Russian" else "win1252"
    with open(cfg, "w") as f:
        f.write("\n".join(keep + ["# Morrowind Multiplayer: Morrowind data", "data=" + cfg_path(df)]
                          + ["fallback-archive=" + a for a in ARCHIVES] + ["content=" + c for c in MASTERS]
                          + ["encoding=" + enc]) + "\n")
    ini = find_ci(game, "Morrowind.ini")
    if ini:
        r = subprocess.run(["./openmw-iniimporter.x86_64", "--ini", ini, "--cfg", cfg, "--no-archives", "--encoding", enc],
                           cwd=GAME, env=dict(os.environ, LD_LIBRARY_PATH="./lib:./lib-extra"),
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        log("Imported Morrowind.ini settings." if r.returncode == 0 else "Note: couldn't import Morrowind.ini (" + r.stderr.strip()[:200] + "); using defaults.")
    with open(STATE_TMP(), "w") as f:
        json.dump({"data": df, "encoding": enc}, f)
    os.replace(STATE_TMP(), STATE)

    # 6) settings.cfg: screen + graphics
    sv = graphics_values("medium")
    if mon:
        (name, w, h, _), idx = mon
        sv["Video"].update({"resolution x": str(w), "resolution y": str(h), "fullscreen": "true", "window border": "true", "screen": str(idx)})
        sv.setdefault("GUI", {})["scaling factor"] = "%.1f" % suggested_scale(h)
        log("Screen: fullscreen %dx%d on %s, menu size %.1fx" % (w, h, name, suggested_scale(h)))
    merge_ini(os.path.join(CFG_DIR, "settings.cfg"), sv)

    # 7) server address + password
    write_client_cfg(SERVER_ADDRESS, SERVER_PORT, pw)

    # 8) launcher + menu entry
    me = os.path.realpath(__file__)
    launcher = os.path.join(INSTALL, "morrowind-multiplayer.py")
    if me != launcher:
        shutil.copy2(me, launcher)
    os.chmod(launcher, 0o755)
    icon = os.path.join(INSTALL, "morrowind-multiplayer.png")
    try:
        download(ICON_URL, icon, "icon")
    except Exception:
        icon = "applications-games"
    add_menu_entries(launcher, icon)

    log("Setup finished.")
    msg = ("Morrowind Multiplayer is installed in " + GAME + ".\n\n"
           "To play: open your apps menu and click \"Morrowind Multiplayer\" (there may also be an icon on your desktop; "
           "if it asks, right-click it and pick \"Allow Launching\").\n\n"
           "First time you join: make up a character name and a password, and remember the password. "
           "You have 60 seconds. Press Y to chat.")
    info(msg)
    if not os.environ.get("MM_NO_START") and ask_yes("Play now? (The first start downloads the server's mods, about 330 MB.)", "Play now", "Later"):
        return play()
    return 0


def STATE_TMP():
    return STATE + ".tmp"


# ---------------------------------------------------------------- play (mod sync + start)
def load_json(p, default):
    try:
        with open(p) as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def save_json(p, v):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p + ".tmp", "w") as f:
        json.dump(v, f)
    os.replace(p + ".tmp", p)


def safe_rel(name):
    n = name.replace("\\", "/")
    if n.startswith("/") or ".." in n.split("/") or ":" in n:
        raise RuntimeError("Unsafe file name in the mod list: " + name)
    return n


def data_root(d, subdirs):
    if subdirs:
        return [os.path.join(d, s) for s in subdirs if os.path.isdir(os.path.join(d, s))]
    names = {"meshes", "textures", "icons", "bookart", "sound", "music", "fonts", "splash", "video", "shaders"}

    def find(x, depth):
        try:
            ents = os.listdir(x)
        except OSError:
            return None
        if any(e.lower() in names and os.path.isdir(os.path.join(x, e)) for e in ents) or \
                any(os.path.splitext(e)[1].lower() in (".esp", ".esm", ".omwaddon", ".bsa") for e in ents):
            return x
        if depth >= 3:
            return None
        for e in sorted(ents):
            p = os.path.join(x, e)
            if os.path.isdir(p) and not e.startswith("."):
                r = find(p, depth + 1)
                if r:
                    return r
        return None
    return [find(d, 0) or d]


def extract(archive, dest):
    with open(archive, "rb") as f:
        head = f.read(6)
    if head[:2] == b"PK":
        root = os.path.realpath(dest)
        with zipfile.ZipFile(archive) as z:
            for m in z.infolist():
                target = os.path.realpath(os.path.join(dest, m.filename.replace("\\", "/")))
                if not target.startswith(root + os.sep):
                    continue
                if m.is_dir():
                    os.makedirs(target, exist_ok=True)
                    continue
                os.makedirs(os.path.dirname(target), exist_ok=True)
                with z.open(m) as src, open(target, "wb") as out:
                    shutil.copyfileobj(src, out)
    elif head[:4] == b"7z\xbc\xaf":
        exe = shutil.which("7z") or shutil.which("7za") or shutil.which("7zr")
        if not exe:
            raise RuntimeError("This mod is a .7z file. Install 7-Zip with:  sudo apt install p7zip-full   then try again.")
        subprocess.run([exe, "x", "-y", "-bso0", "-o" + dest, archive], check=True)
    else:
        raise RuntimeError("Unknown archive type: " + os.path.basename(archive))


MANIFEST = {}


def sync():
    ensure_own_config()
    m = json.loads(fetch_text(MANIFEST_URL))
    MANIFEST.clear()
    MANIFEST.update(m)
    base = m.get("baseUrl") or MANIFEST_URL.rsplit("/", 1)[0] + "/"
    if not base.endswith("/"):
        base += "/"
    log("Mod list version %s" % m.get("version", "?"))

    srv = m.get("server") or {}
    if srv.get("address"):
        write_client_cfg(srv["address"], int(srv.get("port") or SERVER_PORT), srv.get("password") if "password" in srv else None)
        log("Server: %s:%s" % (srv["address"], srv.get("port")))

    pack = os.path.join(MODS, "pack")
    os.makedirs(pack, exist_ok=True)
    st = load_json(os.path.join(MODS, ".state.json"), {"files": {}, "dirs": {}})
    # loose files
    wanted = set()
    for f in m.get("files") or []:
        rel = safe_rel(f["name"])
        wanted.add(rel)
        local = os.path.join(pack, rel)
        cached = st["files"].get(rel)
        if os.path.exists(local) and cached and cached.get("sha") == f["sha256"] and cached.get("mtime") == os.path.getmtime(local):
            continue
        if os.path.exists(local) and sha256_of(local) == f["sha256"]:
            st["files"][rel] = {"sha": f["sha256"], "mtime": os.path.getmtime(local)}
            continue
        os.makedirs(os.path.dirname(local), exist_ok=True)
        url = f.get("url") or base + "/".join(urllib.request.quote(p) for p in rel.split("/"))
        download(url, local + ".dl", rel, f.get("size", 0))
        if sha256_of(local + ".dl") != f["sha256"]:
            os.remove(local + ".dl")
            raise RuntimeError("Download of %s was damaged." % rel)
        os.replace(local + ".dl", local)
        st["files"][rel] = {"sha": f["sha256"], "mtime": os.path.getmtime(local)}
    for rel in list(st["files"]):
        if rel not in wanted:
            try:
                os.remove(os.path.join(pack, rel))
            except OSError:
                pass
            del st["files"][rel]
    # whole mod folders
    dirs = sorted(m.get("dataDirs") or [], key=lambda d: d.get("order", 0))
    names = set()
    for d in dirs:
        name = d["name"]
        if "/" in name or name in ("pack", "extras") or name.startswith("."):
            raise RuntimeError("Bad folder name in the mod list: " + name)
        names.add(name)
        fp = ",".join(f["name"] + ":" + f["sha256"] for f in d.get("files", [])) + "|" + ",".join(d.get("subdirs") or [])
        target = os.path.join(MODS, name)
        if os.path.isdir(target) and st["dirs"].get(name) == fp:
            continue
        log("Installing mod folder " + name)
        staging = target + ".new"
        shutil.rmtree(staging, ignore_errors=True)
        os.makedirs(staging)
        for f in d.get("files", []):
            rel = safe_rel(f["name"])
            url = f.get("url") or base + "/".join(urllib.request.quote(p) for p in rel.split("/"))
            tmp = os.path.join(MODS, ".download-" + os.path.basename(rel))
            download(url, tmp, name, f.get("size", 0))
            if sha256_of(tmp) != f["sha256"]:
                os.remove(tmp)
                raise RuntimeError("Download of %s was damaged." % rel)
            with open(tmp, "rb") as fh:
                h = fh.read(4)
            if h[:2] == b"PK" or h == b"7z\xbc\xaf":
                extract(tmp, staging)
            else:
                dst = os.path.join(staging, rel)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                shutil.copy2(tmp, dst)
            os.remove(tmp)
        shutil.rmtree(target, ignore_errors=True)
        os.replace(staging, target)
        st["dirs"][name] = fp
        save_json(os.path.join(MODS, ".state.json"), st)
    for old in list(st["dirs"]):
        if old not in names:
            shutil.rmtree(os.path.join(MODS, old), ignore_errors=True)
            del st["dirs"][old]
    save_json(os.path.join(MODS, ".state.json"), st)

    # graphics preset from the host (only when it changes)
    g = (m.get("graphics") or {}).get("preset")
    if g and not st.get("graphicsOwn"):    # a player's own choice (the graphics command) is never overridden
        last = st.get("graphics")
        if last is None:
            st["graphics"] = g          # first time: keep what setup chose
        elif last != g:
            merge_ini(os.path.join(CFG_DIR, "settings.cfg"), graphics_values(g))
            st["graphics"] = g
            log("Graphics set to " + g)
        save_json(os.path.join(MODS, ".state.json"), st)

    # load order
    cfg = os.path.join(CFG_DIR, "openmw.cfg")
    lines = []
    for line in open(cfg).read().splitlines():
        k = line.split("=", 1)[0].strip().lower()
        if k in ("content", "fallback-archive") or line.startswith("# Mods from the server"):
            continue
        if k == "data" and cfg_path(MODS).rstrip('"') in line:
            continue
        lines.append(line)
    lines.append("# Mods from the server (managed by morrowind-multiplayer.py)")
    for d in dirs:
        for r in data_root(os.path.join(MODS, d["name"]), d.get("subdirs")):
            lines.append("data=" + cfg_path(r))
    lines.append("data=" + cfg_path(pack))
    lines += ["fallback-archive=" + a for a in ARCHIVES + list(m.get("archives") or [])]
    seen = set()
    for c in MASTERS + list(m.get("loadOrder") or []):
        if c.lower() not in seen:
            seen.add(c.lower())
            lines.append("content=" + c)
    with open(cfg, "w") as f:
        f.write("\n".join(lines) + "\n")
    log("Mods are up to date.")


def add_menu_entries(launcher=None, icon=None):
    """ONE apps-menu and desktop entry, "Morrowind Multiplayer": it starts the custom client (the plain game is the
    fallback if that fails). Run by setup and by play; play also removes the extra entries older launchers made
    ("Test Client", "Graphics"), because more than one icon confused people. Graphics is an option in the first question."""
    launcher = launcher or os.path.join(INSTALL, "morrowind-multiplayer.py")
    if icon is None:
        icon = os.path.join(INSTALL, "morrowind-multiplayer.png")
        if not os.path.exists(icon):
            icon = "applications-games"
    apps = os.path.join(HOME, ".local", "share", "applications")
    os.makedirs(apps, exist_ok=True)
    try:
        d = subprocess.run(["xdg-user-dir", "DESKTOP"], stdout=subprocess.PIPE, text=True).stdout.strip() or os.path.join(HOME, "Desktop")
    except OSError:
        d = os.path.join(HOME, "Desktop")
    for fname, name, comment, args in (
            ("morrowind-multiplayer.desktop", "Morrowind Multiplayer", "Join Big Dawg's Vvardenfell", "play"),):
        desktop = ("[Desktop Entry]\nType=Application\nName=%s\nComment=%s\n"
                   "Exec=python3 \"%s\" %s\nIcon=%s\nTerminal=false\nCategories=Game;\n" % (name, comment, launcher, args, icon))
        entry = os.path.join(apps, fname)
        old = open(entry).read() if os.path.exists(entry) else None
        if old != desktop:
            with open(entry, "w") as f:
                f.write(desktop)
            os.chmod(entry, 0o755)
        try:
            if os.path.isdir(d):
                dst = os.path.join(d, fname)
                if not os.path.exists(dst) or open(dst).read() != desktop:
                    shutil.copy2(entry, dst)
                    os.chmod(dst, 0o755)
                    subprocess.run(["gio", "set", dst, "metadata::trusted", "true"], stderr=subprocess.DEVNULL)
        except OSError:
            pass
    for extra in ("morrowind-multiplayer-test.desktop", "morrowind-multiplayer-graphics.desktop"):
        for folder in (apps, d):
            try:
                os.remove(os.path.join(folder, extra))
            except OSError:
                pass


def self_update():
    """swap in a newer copy of this launcher if one is online, and start again (once)"""
    if os.environ.get("MM_UPDATED"):
        return
    me = os.path.realpath(__file__)
    try:
        new = fetch_text(SCRIPT_URL)
        if len(new) > 1000 and "def play():" in new and new != open(me, encoding="utf-8").read():
            with open(me + ".new", "w", encoding="utf-8") as f:
                f.write(new)
            os.replace(me + ".new", me)
            log("Updated the launcher.")
            os.execve(sys.executable, [sys.executable, me] + sys.argv[1:], dict(os.environ, MM_UPDATED="1"))
    except Exception as e:  # noqa
        log("Couldn't check for a launcher update: " + str(e))


def name_key(name):
    """what names.json holds for a character name: capital letters and extra spaces don't matter"""
    return hashlib.sha256(("mm-name:" + " ".join(name.lower().split())).encode("utf-8")).hexdigest()


def server_names():
    """the server's character names as a set of hashes, or None when the list can't be read (then nothing is checked)"""
    try:
        doc = json.loads(fetch_text(NAMES_URL))
        keys = set(k for k in doc.get("sha256", []) if isinstance(k, str))
        return keys or None
    except Exception as e:  # noqa
        log("Couldn't get the server's character list (%s); the name is not checked this time." % e)
        return None


def made_here():
    try:
        return set(open(MADE_FILE).read().split())
    except OSError:
        return set()


def pick_name(known="fetch"):
    """Ask: new or existing player, and the character name. An existing name is checked against the server's list, so a
    typo is caught here and not in the game (where it would start a new character). Returns the name ("" = let the
    game ask), or None when the player closed the launcher on purpose."""
    saved = ""
    try:
        saved = open(NAME_FILE).read().strip()
    except OSError:
        pass
    if known == "fetch":
        known = server_names()
    made = made_here()

    def exists(n):
        return known is None or name_key(n) in known or name_key(n) in made

    def keep(n, new=False):
        try:
            with open(NAME_FILE, "w") as f:
                f.write(n)
            if new and name_key(n) not in made:
                with open(MADE_FILE, "a") as f:
                    f.write(name_key(n) + "\n")
        except OSError:
            pass
        return n

    if not HAVE_ZENITY and not TTY:      # nobody to ask: behave as before
        return saved
    if saved and known is not None and not exists(saved):
        info("The saved character name '%s' is not on the server. Pick again." % saved)
        saved = ""
    while True:
        if saved:
            options = ["Play as '%s'" % saved, "I have a different character already", "I'm new: make a new character"]
        else:
            options = ["I already have a character", "I'm new: make a new character"]
        options.append(GRAPHICS_OPTION)
        pick = choose("Morrowind Multiplayer: who is playing?", options)
        if pick is None:
            return saved                  # closed the question: carry on like before
        if 0 <= pick < len(options) and options[pick] == GRAPHICS_OPTION:
            try:
                set_graphics("")
            except Exception as e:  # noqa
                log("Couldn't change the graphics: " + str(e))
            continue
        if saved and pick == 0:
            return saved
        want_new = options[pick].startswith("I'm new")
        hint = ""
        while True:
            if want_new:
                n = ask_text(hint + "Make up a name for your NEW character:")
            else:
                n = ask_text(hint + "Your character's name, exactly as you made it (capital letters don't matter):")
            n = " ".join((n or "").split())
            if not n:
                break                     # back to the first question
            if want_new and known is not None and exists(n):
                again = choose("There is already a character called '%s' on the server." % n,
                               ["Pick another name", "'%s' is mine: play as it" % n])
                if again == 1:
                    info("Playing as '%s'. Type your password in the game. If it says the password is wrong, "
                         "you can type quit as the password to leave." % n)
                    return keep(n)
                hint = ""
                continue
            if not want_new and not exists(n):
                hint = "There is no character called '%s' on the server. Check the spelling and try again.\n\n" % n
                again = choose("WRONG NAME: there is no character called '%s' on the server." % n,
                               ["Type the name again", "Make a NEW character called '%s'" % n,
                                "The name is right (the character is brand new): use it anyway"])
                if again == 1:
                    want_new = True
                elif again != 2:
                    continue
            if want_new:
                info("New character '%s'. The game will ask you to create a password: remember it, "
                     "you need it every time you play." % n)
                return keep(n, new=True)
            info("Playing as '%s'. Type your password in the game. If it says the password is wrong, try again, "
                 "or type quit as the password to leave." % n)
            return keep(n)


def type_name_later(name):
    """type the remembered character name into the game's name box once its window is up (needs xdotool)"""
    if not name or not shutil.which("xdotool"):
        return
    code = ("import subprocess,time\n"
            "w=subprocess.run(['xdotool','search','--sync','--onlyvisible','--name','OpenMW|TES3MP'],stdout=subprocess.PIPE,text=True,timeout=120).stdout.split()\n"
            "time.sleep(12)\n"
            "if w:\n"
            " subprocess.run(['xdotool','windowactivate','--sync',w[-1]],timeout=10)\n"
            " subprocess.run(['xdotool','type','--delay','60',%r],timeout=30)\n"
            " subprocess.run(['xdotool','key','Return'],timeout=10)\n" % name)
    subprocess.Popen([sys.executable, "-c", code], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)


CUSTOM = os.path.join(INSTALL, "custom")
USE_CUSTOM = False


def sync_custom_client():
    """the test build of the custom client: manifest "client": {"build": N, "linux": {"url", "sha256"}}, or MM_CLIENT_URL
    (+ MM_CLIENT_SHA256) to try a build before it is in the manifest. Installs beside the stock client in custom/<build>;
    the stock TES3MP folder is never touched. Returns the folder, or None."""
    c = MANIFEST.get("client") or {}
    lin = c.get("linux") or {}
    url, sha, build = os.environ.get("MM_CLIENT_URL") or lin.get("url"), os.environ.get("MM_CLIENT_SHA256") or lin.get("sha256"), c.get("build")
    if not url:
        return None
    if not build:
        build = re.sub(r"[^A-Za-z0-9_.-]", "_", url.rstrip("/").rsplit("/", 1)[-1])
    dest = os.path.join(CUSTOM, str(build))
    mark = os.path.join(dest, ".sha256")
    if not (os.path.exists(os.path.join(dest, "tes3mp-custom.sh")) and (not sha or open(mark).read().strip() == sha.lower())):
        os.makedirs(CUSTOM, exist_ok=True)
        tmp = os.path.join(CUSTOM, "download.tar.gz")
        download(url, tmp, "test client")
        got = sha256_of(tmp)
        if sha and got.lower() != sha.lower():
            os.remove(tmp)
            raise RuntimeError("the test client download didn't match its checksum")
        shutil.rmtree(dest, ignore_errors=True)
        os.makedirs(dest)
        with tarfile.open(tmp) as t:
            for mbr in t.getmembers():
                if mbr.name.startswith("/") or ".." in mbr.name.split("/") or not (mbr.isfile() or mbr.isdir() or mbr.issym()):
                    raise RuntimeError("unexpected file in the test client download: " + mbr.name)
            t.extractall(dest)
        os.remove(tmp)
        with open(mark, "w") as f:
            f.write(got.lower())
        log("Installed test client build %s" % build)
        # keep the newest two builds
        olds = sorted((os.path.join(CUSTOM, d) for d in os.listdir(CUSTOM) if os.path.isdir(os.path.join(CUSTOM, d))), key=os.path.getmtime)
        for d in olds[:-2]:
            shutil.rmtree(d, ignore_errors=True)
    # same settings, data paths and server as the stock client
    for n in ("openmw.cfg", "tes3mp-client-default.cfg", "settings-default.cfg", "gamecontrollerdb.txt"):
        if os.path.exists(os.path.join(GAME, n)):
            shutil.copy2(os.path.join(GAME, n), os.path.join(dest, n))
    return dest


def play():
    self_update()
    try:
        add_menu_entries()
    except Exception as e:  # noqa
        log("Couldn't add the menu entries: " + str(e))
    if not os.path.exists(os.path.join(GAME, "tes3mp.x86_64")):
        error("TES3MP isn't installed yet. Run the setup first.")
        return 1
    zp = None
    if HAVE_ZENITY:
        try:
            zp = subprocess.Popen(["zenity", "--progress", "--pulsate", "--no-cancel", "--auto-close", "--title=Morrowind Multiplayer",
                                   "--text=Checking for mod updates...\n(The first time this downloads about 330 MB.)"],
                                  stdin=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        except OSError:
            zp = None
    err = None
    try:
        sync()
    except Exception as e:  # noqa
        err = str(e)
        log("ERROR: " + err)
    finally:
        if zp:
            try:
                zp.stdin.write("100\n")
                zp.stdin.close()
                zp.wait(timeout=5)
            except Exception:
                zp.kill()
    if err and not ask_yes("Couldn't update the mods:\n" + err + "\n\nIf the server's mods changed, it may not let you in.", "Play anyway", "Cancel"):
        return 1
    try:
        ensure_libs()
    except Exception as e:  # noqa
        log("Couldn't check libraries: " + str(e))
    link_system_config()
    env = dict(os.environ, LD_LIBRARY_PATH="./lib:./lib-extra", XDG_CONFIG_HOME=OWN_CONFIG)
    try:
        name = pick_name()
    except Exception as e:  # noqa
        log("Couldn't ask for the character name (%s); the game will ask." % e)
        name = ""
    if name is None:
        return 0
    if name and not shutil.which("xdotool"):
        log("Install xdotool to have your name typed in for you (sudo apt install xdotool).")
    log("Starting the game...")
    subprocess.Popen(["bash", "./tes3mp-prelaunch", "tes3mp"], cwd=GAME, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).wait()
    custom = None
    if USE_CUSTOM:
        try:
            custom = sync_custom_client()
            if not custom:
                log("No custom client is published right now; starting the plain game.")
        except Exception as e:  # noqa
            log("Couldn't get the test client (%s); starting the normal one." % e)
    if os.environ.get("MM_NO_START"):
        return 0
    if custom:
        type_name_later(name)
        started = time.time()
        rc = subprocess.call(["./tes3mp-custom.sh"], cwd=custom, env=dict(env, LD_LIBRARY_PATH=os.path.join(GAME, "lib") + ":" + os.path.join(GAME, "lib-extra")))
        if rc == 0 or time.time() - started > 30:
            return rc
        log("The test client stopped right away (code %s); starting the normal one." % rc)
    type_name_later(name)
    os.chdir(GAME)
    os.execve("./tes3mp.x86_64", ["./tes3mp.x86_64"], dict(env, PWD=GAME))


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    # the one icon starts the custom client; --plain (or MM_CUSTOM=0) starts the plain game. --custom is still accepted.
    USE_CUSTOM = "--plain" not in sys.argv[2:] and os.environ.get("MM_CUSTOM") != "0"
    try:
        if cmd == "play":
            sys.exit(play())
        if cmd == "fixlibs":
            ensure_libs()
            sys.exit(0)
        if cmd == "graphics":
            sys.exit(set_graphics(sys.argv[2].lower() if len(sys.argv) > 2 else ""))
        if cmd == "sync":
            sync()
            sys.exit(0)
        sys.exit(setup())
    except KeyboardInterrupt:
        sys.exit(1)
    except Exception as e:  # noqa
        error(str(e))
        log("ERROR: " + repr(e))
        sys.exit(1)
