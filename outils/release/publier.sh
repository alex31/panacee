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
version=$(dpkg-parsechangelog --show-field Version)
arch=$(dpkg --print-architecture)
amont=${version%-*}
tag="v$amont"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+-[0-9]+ubuntu[0-9]+(\.[0-9]+)*$ ]] || erreur "Version incompatible avec la mise à jour intégrée."
dossier="$racine/dist/$version"
app="panacee_${version}_${arch}.deb"
data="panacee-data_${version}_all.deb"
commit=$(git rev-parse HEAD)
[[ -r "$dossier/COMMIT" && $(cat "$dossier/COMMIT") == "$commit" ]] || erreur "Reconstruire les paquets pour le commit courant."
[[ -f "$dossier/$app" && -f "$dossier/$data" ]] || erreur "Les deux paquets sont nécessaires."
(cd "$dossier" && sha256sum "$data" "$app" | cmp - SHA256SUMS) || erreur "Empreintes des paquets incorrectes."
if git rev-parse -q --verify "refs/tags/$tag" >/dev/null; then
    [[ $(git rev-parse "$tag^{commit}") == "$commit" ]] || erreur "Cette étiquette désigne déjà un autre commit."
fi
depot=alex31/panacee
case $(git remote get-url --push origin) in
    https://github.com/"$depot" | https://github.com/"$depot".git | git@github.com:"$depot".git) ;;
    *) erreur "La destination origin n'est pas $depot." ;;
esac
cat > "$dossier/NOTES.md" <<EOF
**Panacée $amont pour Ubuntu 26.04 LTS ($arch)**

Correction locale du français et de l’anglais, dictionnaires et connecteurs.
Le premier clic affiche les fautes soulignées et les corrections encadrées.
Vous pouvez ensuite tout accepter, examiner les propositions une par une
ou corriger ensemble les occurrences identiques.

Les deux paquets fonctionnent ensemble. Téléchargez les deux fichiers .deb ci-dessous,
puis lancez cette commande depuis leur dossier.

\`\`\`bash
sudo apt install ./$data ./$app
\`\`\`

Ouvrez Panacée depuis le menu des applications. Les extensions Firefox et Thunderbird
sont dans \`/usr/share/panacee/\`. Elles nécessitent les versions .deb des deux applications.
Le XPI de Firefox est signé par Mozilla.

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
    git tag -a "$tag" "$commit" -m "Panacée $amont pour Ubuntu 26.04 LTS"
fi
git push --atomic --no-follow-tags --set-upstream origin refs/heads/main:refs/heads/main "refs/tags/$tag:refs/tags/$tag"
gh release create "$tag" --repo "$depot" --verify-tag --draft \
    --title "Panacée $amont · Ubuntu 26.04 LTS" --notes-file "$dossier/NOTES.md" \
    "$dossier/$app" "$dossier/$data"
# Vérifier les octets stockés avant de rendre la release publique.
controle=$(mktemp -d)
trap 'rm -rf -- "$controle"' EXIT
gh release download "$tag" --repo "$depot" --dir "$controle" --pattern '*.deb'
(cd "$controle" && sha256sum --check --strict "$dossier/SHA256SUMS")
gh release edit "$tag" --repo "$depot" --draft=false --latest
gh release view "$tag" --repo "$depot" --json url --jq .url
