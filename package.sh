#!/bin/sh
# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 SEN Labs e.U.
#
# Builds the SEN core HPKG from bin/sen_server (run ./build.sh first).
# The package is written to the repository root; set REVISION to override the revision (default 1).
set -e
cd "$(dirname "$0")"

APP=bin/sen_server
RDEF=src/resources/sen_server.rdef
[ -f "$APP" ] || { echo "$APP not found, run ./build.sh first" >&2; exit 1; }
[ -f bin/sen_settings ] || { echo "bin/sen_settings not found, run ./build.sh first" >&2; exit 1; }
[ -f bin/sen_flow ] || { echo "bin/sen_flow not found, run ./build.sh first" >&2; exit 1; }
[ -f bin/sen_access ] || { echo "bin/sen_access not found, run ./build.sh first" >&2; exit 1; }
[ -f bin/sen_access_addon ] || { echo "bin/sen_access_addon not found, run ./build.sh first" >&2; exit 1; }

# version from the app_version resource, a development build becomes a pre-release, a beta is 1.0.0~beta1
major=$(sed -n 's/^[[:space:]]*major[[:space:]]*=[[:space:]]*\([0-9]*\).*/\1/p' $RDEF | head -n1)
middle=$(sed -n 's/^[[:space:]]*middle[[:space:]]*=[[:space:]]*\([0-9]*\).*/\1/p' $RDEF | head -n1)
minor=$(sed -n 's/^[[:space:]]*minor[[:space:]]*=[[:space:]]*\([0-9]*\).*/\1/p' $RDEF | head -n1)
VERSION="$major.$middle.$minor"
internal=$(sed -n 's/^[[:space:]]*internal[[:space:]]*=[[:space:]]*\([0-9]*\).*/\1/p' $RDEF | head -n1)
# the stage and its count come from the resource (About shows 1.0.0-beta.3 for the package 1.0.0~beta3, 2.0.0-develop.1 for 2.0.0~develop.1);
# SEN_VERSION_SUFFIX replaces the suffix of a development version (SEN_VERSION_SUFFIX=preview1: 1.0.0~preview1)
if grep -q 'variety[[:space:]]*=[[:space:]]*B_APPV_DEVELOPMENT' $RDEF; then
	suffix=develop
	[ "${internal:-0}" -gt 0 ] && suffix=develop.$internal
	VERSION="$VERSION~${SEN_VERSION_SUFFIX:-$suffix}"
fi
if grep -q 'variety[[:space:]]*=[[:space:]]*B_APPV_BETA' $RDEF; then
	VERSION="$VERSION~beta${internal:-1}"
fi
if grep -q 'variety[[:space:]]*=[[:space:]]*B_APPV_GAMMA' $RDEF; then
	VERSION="$VERSION~rc${internal:-1}"
fi
VERSION="$VERSION-${REVISION:-1}"
ARCH=$(getarch)

STAGE=package-build
rm -rf $STAGE
mkdir -p $STAGE/apps $STAGE/bin $STAGE/add-ons/Tracker $STAGE/data/user_launch $STAGE/data/sen-core/icons $STAGE/data/licenses $STAGE/documentation/packages/sen_core

# the server, and the command "sen" for its options (it starts the server by its path in the package)
cp -a $APP bin/sen_access $STAGE/bin/

# SEN Settings too has a window: the file has the name that people know it by (the Deskbar shows it), "sen_settings" stays as a command for the Terminal
cp -a bin/sen_settings "$STAGE/apps/SEN Settings"
ln -s "../apps/SEN Settings" $STAGE/bin/sen_settings

# SEN Flow is a program with a window, its file has the name that people know it by (the Deskbar shows it); "sen_flow" stays as a command for the Terminal
cp -a bin/sen_flow "$STAGE/apps/SEN Flow"
ln -s "../apps/SEN Flow" $STAGE/bin/sen_flow

# the Tracker add-on "Set Access to…" (Akita loads the add-ons of Tracker, too): it starts sen_access with the selection
cp -a bin/sen_access_addon "$STAGE/add-ons/Tracker/Set Access to…"
./create-sen-wrapper.sh $STAGE/bin/sen_server $STAGE/bin /boot/system/bin/sen_server >/dev/null

# the server is started with the session, like the mail server (it waits for the Deskbar to put its item there)
cp -a package/user_launch $STAGE/data/user_launch/sen_server

# the scripts that make the indices of a system (the server and the ontology installer create them, too) and repair them when they are damaged
cp -a create-sen-indices.sh repair-sen-indices.sh $STAGE/data/sen-core/

# the icon of the Library folders is a separate work under the Design Science License: it is shipped unchanged as a file of its own (its Source Data), with the notice
# and the text of the license (also as a license of the system, where Haiku keeps them)
cp -a data/icons/library-folder.hvif data/icons/library-folder.COPYING $STAGE/data/sen-core/icons/
sed '1,/^-----/d' data/icons/library-folder.COPYING | sed '1{/^$/d;}' > "$STAGE/data/licenses/Design Science License"

# the documentation: the page that the About window opens for donations, and the texts
cp -a docs/support.html README.md LICENSE $STAGE/documentation/packages/sen_core/

sed -e "s|@VERSION@|$VERSION|g" -e "s|@ARCH@|$ARCH|g" package/PackageInfo.in > $STAGE/.PackageInfo

PACKAGE=sen_core-$VERSION-$ARCH.hpkg
rm -f $PACKAGE
package create -C $STAGE $PACKAGE
rm -rf $STAGE
echo "created $PACKAGE"
