#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Par défaut, vérifier la livraison localement. --publier autorise l'envoi public.
set -euo pipefail
export LC_ALL=C.UTF-8
racine=$(cd "$(dirname "$0")/../.." && pwd)
cd "$racine"

erreur() { echo "Publication interrompue — $*" >&2; exit 1; }
[[ $# == 0 || ( $# == 1 && $1 == --publier ) ]] || erreur "Usage : $0 [--publier]"
[[ $(git branch --show-current) == main ]] || erreur "Seule la branche main est publiée."
[[ -z $(git status --porcelain) ]] || erreur "Vérifier les modifications non commitées."
source outils/release/versions.sh
tag="v$amont"
dossier="$racine/dist/$tag"
commit=$(git rev-parse HEAD)
fichiers=()
for version in "$version_debian" "$version_ubuntu"; do
    lot="$racine/dist/$version"
    [[ -r "$lot/COMMIT" && $(cat "$lot/COMMIT") == "$commit" ]] || erreur "Construire $version au commit $commit."
    app="panacee_${version}_${arch}.deb"
    data="panacee-data_${version}_all.deb"
    for nom in "$data" "$app"; do
        [[ -f "$lot/$nom" ]] || erreur "Paquet manquant — $nom"
        [[ $(dpkg-deb --showformat='${Package}_${Version}_${Architecture}.deb' --show "$lot/$nom") == "$nom" ]] || erreur "Métadonnées incompatibles — $nom"
        fichiers+=("$lot/$nom")
    done
    [[ $(dpkg-deb -f "$lot/$app" Depends) == *"panacee-data (= $version)"* ]] || erreur "Dépendance incorrecte — $app"
    (cd "$lot" && sha256sum "$data" "$app" | cmp - SHA256SUMS) || erreur "Empreintes incorrectes pour $version."
done
if git rev-parse -q --verify "refs/tags/$tag" >/dev/null; then
    [[ $(git rev-parse "$tag^{commit}") == "$commit" ]] || erreur "Cette étiquette désigne déjà un autre commit."
fi
depot=alex31/panacee
case $(git remote get-url --push origin) in
    https://github.com/"$depot" | https://github.com/"$depot".git | git@github.com:"$depot".git) ;;
    *) erreur "La destination origin n'est pas $depot." ;;
esac
mkdir -p "$dossier"
cat "dist/$version_debian/SHA256SUMS" "dist/$version_ubuntu/SHA256SUMS" > "$dossier/SHA256SUMS"
telechargement="https://github.com/$depot/releases/download/$tag"
installation() {
    local systeme=$1 version=$2
    local application="panacee_${version}_${arch}.deb" donnees="panacee-data_${version}_all.deb"
    cat <<EOF
### $systeme

[Télécharger panacee]($telechargement/$application) · [Télécharger panacee-data]($telechargement/$donnees)

\`\`\`bash
sudo apt install ./$donnees ./$application
\`\`\`
EOF
}
cat > "$dossier/NOTES.md" <<EOF
**Panacée $amont pour Debian 13 et Ubuntu 26.04 LTS ($arch)**

Correction locale du français et de l’anglais, dictionnaires et connecteurs.

- **WordCraft** : Panacée corrige le document ouvert ou la sélection.
- **Moins de fausses alertes** d’accord sur du texte courant, en français et en anglais,
  au prix d’un peu moins de fautes d’accord corrigées.
- L’éditeur reste ouvert si vous écrivez pendant une correction.
- Une lecture de mémoire hors limites est corrigée pour certains mots inconnus.
- Les extensions **Firefox et Thunderbird 0.1.1** préviennent quand Panacée ne démarre pas.
  Si rien ne s’ouvre depuis Firefox, [un profil AppArmor est peut-être en cause](https://github.com/$depot/blob/$tag/README.md#firefox).
- Le bouton **Mettre à jour…** n’apparaît que pour une nouvelle version adaptée à votre système.

Pour une première installation, téléchargez uniquement les deux fichiers de votre
distribution et lancez la commande correspondante dans leur dossier.

$(installation "Debian 13 stable (Trixie)" "$version_debian")

$(installation "Ubuntu 26.04 LTS" "$version_ubuntu")

### Après installation

Ouvrez Panacée depuis le menu des applications. Si vous avez aussi une copie locale
dans \`~/.local/bin\`, lancez \`/usr/bin/panacee\` pour utiliser le paquet installé.
Les extensions Firefox et Thunderbird sont dans \`/usr/share/panacee/\`.
Elles nécessitent les versions .deb des deux applications.
Le XPI de Firefox est signé par Mozilla. Si vous aviez déjà ajouté ces extensions,
installez les nouvelles : la mise à jour des paquets ne les remplace pas.

[Mode d'emploi et installation des connecteurs](https://github.com/$depot/blob/$tag/README.md#connecteurs)
· [Mesures de correction](https://github.com/$depot/blob/$tag/docs/duel-antidote.md)

### Empreintes SHA-256

\`\`\`
$(cat "$dossier/SHA256SUMS")
\`\`\`
EOF

echo "$depot · $tag · $commit"
cat "$dossier/NOTES.md"
if [[ $# == 0 ]]; then
    echo "Vérification locale terminée. Aucun envoi."
    exit 0
fi
# Pas de push global des branches. Aucun remplacement forcé d'un tag ou d'un fichier.
gh auth status --hostname github.com >/dev/null 2>&1 || erreur "Connectez-vous avec gh auth login."
[[ $(gh repo view "$depot" --json visibility --jq .visibility) == PUBLIC ]] || erreur "Vérifier le dépôt de destination."
if gh release view "$tag" --repo "$depot" >/dev/null 2>&1; then
    erreur "La release $tag existe déjà. Vérifier également les brouillons."
fi
if ! git rev-parse -q --verify "refs/tags/$tag" >/dev/null; then
    git tag -a "$tag" "$commit" -m "Panacée $amont pour Debian 13 et Ubuntu 26.04 LTS"
fi
git push --atomic --no-follow-tags --set-upstream origin refs/heads/main:refs/heads/main "refs/tags/$tag:refs/tags/$tag"
gh release create "$tag" --repo "$depot" --verify-tag --draft \
    --title "Panacée $amont · Debian 13 et Ubuntu 26.04 LTS" --notes-file "$dossier/NOTES.md" \
    "${fichiers[@]}"
# Vérifier les octets stockés avant de rendre la release publique.
controle=$(mktemp -d)
trap 'rm -rf -- "$controle"' EXIT
gh release download "$tag" --repo "$depot" --dir "$controle" --pattern '*.deb'
[[ $(find "$controle" -type f -name '*.deb' | wc -l) == 4 ]] || erreur "Quatre fichiers .deb attendus dans le brouillon."
(cd "$controle" && sha256sum --check --strict "$dossier/SHA256SUMS")
gh release edit "$tag" --repo "$depot" --draft=false --latest
gh release view "$tag" --repo "$depot" --json url --jq .url
