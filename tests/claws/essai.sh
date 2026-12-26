#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Essai de bout en bout : vrai Claws Mail et vraie Panacée, sur un écran virtuel, avec un
# dossier personnel jetable. Demande kwin_wayland, claws-mail et python3-gi (Atspi).
#
#   tests/claws/essai.sh build/panacee
set -euo pipefail
panacee=$(realpath "$1"); ici=$(cd "$(dirname "$0")" && pwd)
base=$(mktemp -d "${TMPDIR:-/tmp}/panacee-claws-XXXX")
trap 'rm -rf "$base"' EXIT
mkdir -p "$base"/{.claws-mail,run,Mail/{inbox,sent,draft,queue,trash}}; chmod 700 "$base/run"
cat > "$base/.claws-mail/clawsrc" <<FIN
[Common]
ext_editor_command='$panacee' --message '%s'
autosave=0
FIN
cat > "$base/.claws-mail/accountrc" <<'FIN'
[Account: 1]
account_name=Essai
is_default=1
name=Essai
address=moi@exemple.invalid
protocol=4
receive_server=exemple.invalid
smtp_server=exemple.invalid
user_id=moi
auto_signature=0
FIN
cat > "$base/.claws-mail/folderlist.xml" <<'FIN'
<?xml version="1.0" encoding="UTF-8"?>
<folderlist>
<folder type="mh" name="Mail" path="Mail" collapsed="0">
<folderitem type="inbox" name="inbox" path="inbox" /><folderitem type="outbox" name="sent" path="sent" />
<folderitem type="draft" name="draft" path="draft" /><folderitem type="queue" name="queue" path="queue" />
<folderitem type="trash" name="trash" path="trash" />
</folder>
</folderlist>
FIN
printf 'To: a@exemple.invalid\nSubject: Sujet\n\n%s\n' "Les enfants que j'ai vus hier dans le grand parc de la ville près de la
maison était très contents.

Le 12/05/2026,
Untel <u@exemple.invalid> a écrit :

> Les enfants était là.

Les fleurs était belles." > "$base/message.txt"
env -u DISPLAY -u WAYLAND_DISPLAY -u SESSION_MANAGER HOME="$base" XDG_RUNTIME_DIR="$base/run" XDG_CONFIG_HOME="$base/config" \
  XDG_CACHE_HOME="$base/cache" GDK_BACKEND=wayland QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1 PANACEE_ESSAI="$panacee" \
  timeout 55 dbus-run-session -- kwin_wayland --virtual --no-lockscreen --no-global-shortcuts --socket wayland-essai \
  --exit-with-session "python3 $ici/pilote.py $base" > "$base/journal" 2>&1 || true
grep -E '^(ok|ÉCHEC|   |[0-9]+ réussis)' "$base/journal" || tail -40 "$base/journal"
! grep -q '^ÉCHEC' "$base/journal" && grep -q 'réussis' "$base/journal"
