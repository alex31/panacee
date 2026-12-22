#!/usr/bin/env bash
# Remplace Thunderbird « snap » par le paquet Debian de l'équipe Mozilla d'Ubuntu
# (ppa:mozillateam/ppa). Rien d'autre n'est pris dans ce dépôt : Firefox ne change pas.
#
#   sudo outils/thunderbird-sans-snap.sh
#
# Pour revenir en arrière : supprimez les deux fichiers ci-dessous, puis
#   sudo apt update && sudo apt install --allow-downgrades thunderbird=2:1snap1* && sudo snap install thunderbird
set -euo pipefail
sources=/etc/apt/sources.list.d/mozillateam-thunderbird.sources
priorites=/etc/apt/preferences.d/mozillateam-thunderbird

arreter() { echo "Arrêt : $*" >&2; exit 1; }

[ "$(id -u)" = 0 ] || arreter "lancez ce script avec sudo."
. /etc/os-release
[ "${ID:-}" = ubuntu ] || arreter "ce script est prévu pour Ubuntu et ses variantes."
! pgrep -x 'thunderbird(-bin)?' > /dev/null || arreter "fermez d'abord Thunderbird."

# Un profil dans le snap contient des courriels : on n'y touche pas à l'aveugle.
for profil in /root/snap/thunderbird/common/.thunderbird /home/*/snap/thunderbird/common/.thunderbird; do
  [ -e "$profil" ] || continue
  ancien=${profil%/snap/thunderbird/common/.thunderbird}/.thunderbird
  [ -e "$ancien" ] || arreter "le snap contient un profil. Copiez-le d'abord, sans sudo, puis relancez :
  cp -a '$profil' '$ancien'"
  echo "Note : $ancien existe déjà, c'est ce profil que le paquet utilisera."
done

echo "== Dépôt de l'équipe Mozilla d'Ubuntu"
# Clé 738B EB93 21D1 AAEC 13EA  9391 AEBD F481 9BE2 1867, valable pour ce seul dépôt.
cat > "$sources" <<FIN
Types: deb
URIs: https://ppa.launchpadcontent.net/mozillateam/ppa/ubuntu/
Suites: $VERSION_CODENAME
Components: main
Signed-By:
FIN
cat >> "$sources" <<'FIN'
 -----BEGIN PGP PUBLIC KEY BLOCK-----
 .
 mQINBGYov84BEADSrLhiWvqL3JJ3fTxjCGD4+viIUBS4eLSc7+Q7SyHm/wWfYNwT
 EqEvMMM9brWQyC7xyE2JBlVk5/yYHkAQz3f8rbkv6ge3J8Z7G4ZwHziI45xJKJ0M
 9SgJH24WlGxmbbFfK4SGFNlg9x1Z0m5liU3dUSfhvTQdmBNqwRCAjJLZSiS03IA0
 56V9r3ACejwpNiXzOnTsALZC2viszGiI854kqhUhFIJ/cnWKSbAcg6cy3ZAsne6K
 vxJVPsdEl12gxU6zENZ/4a4DV1HkxIHtpbh1qub1lhpGR41ZBXv+SQhwuMLFSNeu
 UjAAClC/g1pJ0gzI0ko1vcQFv+Q486jYY/kv+k4szzcB++nLILmYmgzOH0NEqT57
 XtdiBWhlb6oNfF/nYZAaToBU/QjtWXq3YImG2NiCUrCj9zAKHdGUsBU0FxN7HkVB
 B8aF0VYwB0I2LRO4Af6Ry1cqMyCQnw3FVh0xw7Vz4gQ57acUYeAJpT68q8E2XcUx
 riEP65/MBPoFlANLVMSrnsePEXmVzdysmXKnFVefeQ4E3dIDufXUIhrfmL1pMdTG
 anhmDEjY7I3pQQQIaLpnNhhSDZKDSk9C/Ax/8gEUgnnmd6BwZxh8Q7oDXcm2tyeu
 n2m9wCZI/eJI9P9G8ON8AkKvG4xFR+eqhowwzu7TLDr3feliG+UN+mJ8jwARAQAB
 tB5MYXVuY2hwYWQgUFBBIGZvciBNb3ppbGxhIFRlYW2JAk4EEwEKADgWIQRzi+uT
 IdGq7BPqk5GuvfSBm+IYZwUCZii/zgIbAwULCQgHAgYVCgkICwIEFgIDAQIeAQIX
 gAAKCRCuvfSBm+IYZ38/D/46eEIyG7Gb65sxt3QnlIN0+90kUjz83QpCnIyALZDc
 H2wPYBCMbyJFMG+rqVE8Yoh6WF0Rqy76LG+Y/xzO9eKIJGxVcSU75ifoq/M7pI1p
 aiqA9T8QcFBmo83FFoPvnid67aqg/tFsHl+YF9rUxMZndGRE9Hk96lkH1Y2wHMEs
 mAa582RELVEDDD2ellOPmQr69fRPa5IdJHkXjqGtoNQy5hAp49ofMLmeQ82d2OA+
 kpzgiuSw8Nh1VrMZludcUArSQDCHoXuiPG/7Wn9Vy6fvKkTQK3mCW8i5HgCa0qxe
 vOKlDMz4virEEADMBs79iIyM6w1xm8JOD4734sgii2MPcQgmAlbu5LyBM5FfuO0u
 rTMvZM0btSWQX3nIsxQ3far9MJvUT4nebhTo59cED+1EjkD14mReTHwtWt1aye/b
 I8Rvor15RFiB8Ku6c41YmNKarSCzJDs4VEfsos4oMieEqA98J4ZOX67IT++ortcB
 uXmDJgvzGWEeyVOMoc/4oDJHNQjJg9XRGy8b/J3AVhk2BE/CD4lKhX3hWGbufrQz
 E8ENWuT4m3igQnBmOsrGlBPYIOKZvczQxri01vcKY95dKXb1jtnR9yR+JKgEP388
 1B/8dEohynhMnzEqR9TIMEEy9Y8RKZ+Jiy+/Lg2XGrChiLsouUetfMQww6BTK+++
 pw==
 =tIux
 -----END PGP PUBLIC KEY BLOCK-----
FIN

# 1001 : au-dessus de 1000, pour passer devant le paquet de transition d'Ubuntu,
# dont le numéro de version est artificiellement plus grand.
cat > "$priorites" <<'FIN'
Package: thunderbird thunderbird-locale-* thunderbird-gnome-support
Pin: release o=LP-PPA-mozillateam
Pin-Priority: 1001

Package: thunderbird thunderbird-locale-* thunderbird-gnome-support
Pin: release o=Ubuntu
Pin-Priority: -1

Package: *
Pin: release o=LP-PPA-mozillateam
Pin-Priority: -1
FIN

# En cas d'échec avant l'installation, le système reste comme il était.
trap 'rm -f "$sources" "$priorites"; echo "Échec : dépôt retiré, rien n'"'"'a été remplacé." >&2' ERR
apt-get update -o Dir::Etc::sourcelist="$sources" -o Dir::Etc::sourceparts=- -o APT::Get::List-Cleanup=0 -o APT::Update::Error-Mode=any
version=$(apt-cache policy thunderbird | sed -n 's/^ *Candid[^:]*: *//p')
case $version in *snap* | '' | '('*) echo "Aucun vrai paquet Thunderbird pour $VERSION_CODENAME." >&2; false ;; esac

echo "== Installation de Thunderbird $version"
trap - ERR
# Un autre paquet resté à moitié installé peut faire échouer apt : seul Thunderbird compte ici.
apt-get install -y --allow-downgrades thunderbird thunderbird-locale-fr || echo "apt a signalé une erreur, vérification…" >&2
[ "$(dpkg-query -W -f '${db:Status-Status} ${Version}' thunderbird)" = "installed $version" ] \
  || arreter "Thunderbird n'a pas été installé ; le snap est gardé."

if snap list thunderbird > /dev/null 2>&1; then
  echo "== Retrait du snap"
  snap remove thunderbird
fi

echo
echo "Terminé : $(dpkg-query -W -f '${Package} ${Version}' thunderbird), $(readlink -f "$(command -v thunderbird)")"
