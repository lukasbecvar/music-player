# Packages the prebuilt static binary tree made by build.sh (rpmbuild -bb, see build.sh).
%global debug_package %{nil}
%global __strip /bin/true
%global _build_id_links none

Name:           music-player
Version:        %{mp_version}
Release:        1
Summary:        Offline music player
License:        MIT
BuildArch:      x86_64
AutoReqProv:    no
Requires:       glibc >= 2.35
Recommends:     mesa-libGL mesa-libEGL libxkbcommon libwayland-client libX11 dbus-libs pulseaudio-libs

%description
Music Player reads a folder with music and offers it by song, album and artist,
with playlists, a queue, gapless playback and ReplayGain. It never changes the
music files and never connects to the internet.

%install
mkdir -p %{buildroot}
cp -a %{mp_root}/. %{buildroot}/

%files
/usr/bin/music-player
/usr/share/applications/music-player.desktop
/usr/share/icons/hicolor/*/apps/music-player.*
/usr/share/doc/music-player/README.MD
/usr/share/licenses/music-player/LICENSE
