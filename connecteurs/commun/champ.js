// SPDX-License-Identifier: GPL-3.0-or-later
"use strict";

// Lit et modifie le champ de texte de la page. Injecté seulement à la demande.
if (!window.panacee) {
  window.panacee = (() => {
    // Textes d'un courriel que l'utilisateur n'écrit pas : citations, message transféré, signature.
    const CITATIONS =
      "blockquote[type=cite], .gmail_quote, .moz-cite-prefix, .moz-forward-container, .moz-signature, [_moz_quote]";
    // Thunderbird, message en texte brut : un cadre de lignes commençant par « > ».
    const citation = (e, style) =>
      e.matches(CITATIONS) || (e.localName === "span" && style.display === "block" && /^\s*>/.test(e.textContent));
    let champ = null; // { element, riche, texte, jeton }

    const pause = (ms) => new Promise((fin) => setTimeout(fin, ms));

    // --- Lecture ----------------------------------------------------------

    // Texte visible d'un éditeur riche, avec la position de chaque caractère
    // dans le document : { texte, carte: [{ noeud, decalage } | null] }.
    // null désigne un saut de ligne dû à la mise en page.
    function lineariser(racine) {
      let texte = "";
      const carte = [];
      const ajouter = (c, position) => {
        texte += c;
        carte.push(position);
      };
      const sautDeBloc = () => {
        if (texte && !texte.endsWith("\n")) ajouter("\n", null);
      };
      const parcourir = (noeud) => {
        if (noeud.nodeType === Node.TEXT_NODE) {
          const style = getComputedStyle(noeud.parentElement).whiteSpace;
          const garder = /^(pre|break-spaces)/.test(style);
          const donnees = noeud.data;
          for (let i = 0; i < donnees.length; i++) {
            let c = donnees[i];
            if (!garder && /[ \t\n\r\f]/.test(c)) {
              if (!texte || /[ \n]$/.test(texte)) continue; // espace que le navigateur n'affiche pas
              c = " ";
            } else if (c === "\r") {
              c = " ";
            }
            ajouter(c, { noeud, decalage: i });
          }
          return;
        }
        if (noeud.nodeType !== Node.ELEMENT_NODE) return;
        if (noeud.localName === "br") return ajouter("\n", null);
        const style = getComputedStyle(noeud);
        const exclu =
          style.display === "none" ||
          noeud.matches("script, style, textarea, select, button") ||
          (noeud !== racine && (!noeud.isContentEditable || citation(noeud, style)));
        const bloc = noeud !== racine && !/^(inline|contents)/.test(style.display);
        if (exclu) {
          if (bloc) sautDeBloc();
          return;
        }
        if (bloc) sautDeBloc();
        for (const enfant of noeud.childNodes) parcourir(enfant);
        if (bloc) sautDeBloc();
      };
      parcourir(racine);
      return { texte, carte };
    }

    const lire = (c) => (c.riche ? lineariser(c.element).texte : c.element.value);

    // Partie sélectionnée du champ : { debut, longueur }, ou null.
    function selectionDans({ element, riche }) {
      if (!riche) {
        const { selectionStart: debut, selectionEnd: fin } = element;
        return fin > debut ? { debut, longueur: fin - debut } : null;
      }
      const selection = document.getSelection();
      if (!selection.rangeCount || selection.isCollapsed) return null;
      const plage = selection.getRangeAt(0);
      if (!plage.intersectsNode(element)) return null;
      const { carte } = lineariser(element);
      const dedans = (p) =>
        p && plage.comparePoint(p.noeud, p.decalage) >= 0 && plage.comparePoint(p.noeud, p.decalage + 1) <= 0;
      const debut = carte.findIndex(dedans);
      return debut < 0 ? null : { debut, longueur: carte.findLastIndex(dedans) + 1 - debut };
    }

    function elementActif() {
      let e = document.activeElement;
      while (e && e.shadowRoot && e.shadowRoot.activeElement) e = e.shadowRoot.activeElement;
      return e;
    }

    // Ce cadre a-t-il le curseur ? Les cadres gardent chacun leur élément actif.
    function cadreActif() {
      try {
        for (let w = window; w !== w.parent; w = w.parent)
          if (w.parent.document.activeElement !== w.frameElement) return false;
        return true;
      } catch {
        return document.hasFocus(); // cadre d'un autre site
      }
    }

    // message : la page entière est un courriel en cours de rédaction.
    function capturer(idElement, message) {
      if (message) idElement = null;
      const parMenu = idElement !== null && idElement !== undefined;
      const e = message ? document.body : parMenu ? browser.menus.getTargetElement(idElement) : elementActif();
      const actif = message || parMenu || cadreActif();
      if (!e || e.localName === "iframe" || e.localName === "frame") return { actif: false };

      let element = e;
      let riche = false;
      if (e.localName === "textarea" || e.localName === "input") {
        if (e.localName === "input" && !["text", "search"].includes(e.type))
          return { actif, refus: "Ce type de champ ne se corrige pas." };
        if (e.readOnly || e.disabled) return { actif, refus: "Ce champ n'est pas modifiable." };
      } else if (e.isContentEditable || document.designMode === "on") {
        riche = true;
        if (document.designMode === "on") element = document.body;
        else while (element.parentElement && element.parentElement.isContentEditable) element = element.parentElement;
      } else {
        return { actif, refus: "Placez d'abord le curseur dans un champ de texte." };
      }
      // randomUUID() n'existe pas dans les pages http:// ni dans un message de Thunderbird.
      const nouveau = { element, riche, jeton: crypto.getRandomValues(new Uint32Array(4)).join("-") };
      nouveau.texte = lire(nouveau);
      if (!nouveau.texte.trim()) return { actif, refus: message ? "Le message est vide." : "Ce champ est vide." };
      champ = nouveau;
      return { actif, texte: champ.texte, selection: selectionDans(champ), jeton: champ.jeton };
    }

    // --- Écriture ---------------------------------------------------------

    const appliquer = (texte, modifications) => {
      let resultat = "";
      let position = 0;
      for (const m of modifications) {
        resultat += texte.slice(position, m.debut) + m.texte;
        position = m.debut + m.longueur;
      }
      return resultat + texte.slice(position);
    };

    // execCommand est ancien, mais c'est la seule voie qui garde l'annulation
    // (Ctrl+Z) et prévient les éditeurs de la page comme une vraie frappe.
    const saisir = (texte) =>
      texte ? document.execCommand("insertText", false, texte) : document.execCommand("delete");

    function ecrireSimple(element, attendu) {
      const avant = element.value;
      let debut = 0;
      let fin = 0;
      const court = Math.min(avant.length, attendu.length);
      while (debut < court && avant[debut] === attendu[debut]) debut++;
      while (fin < court - debut && avant.at(-1 - fin) === attendu.at(-1 - fin)) fin++;
      element.focus({ preventScroll: true });
      element.setSelectionRange(debut, avant.length - fin);
      saisir(attendu.slice(debut, attendu.length - fin));
      if (element.value !== attendu) {
        // Passe par l'accesseur d'origine : React et d'autres surveillent le leur.
        const prototype = element.localName === "textarea" ? HTMLTextAreaElement : HTMLInputElement;
        Object.getOwnPropertyDescriptor(prototype.prototype, "value").set.call(element, attendu);
        element.dispatchEvent(new InputEvent("input", { bubbles: true, inputType: "insertReplacementText" }));
      }
    }

    function selectionner(carte, debut, fin) {
      const plage = document.createRange();
      const avant = (i) => {
        while (i >= 0 && !carte[i]) i--;
        return i;
      };
      const apres = (i) => {
        while (i < carte.length && !carte[i]) i++;
        return i;
      };
      // Début : sur le caractère lui-même, sinon juste après le précédent.
      let i = debut < fin && carte[debut] ? debut : avant(debut - 1);
      if (debut < fin && carte[debut]) plage.setStart(carte[i].noeud, carte[i].decalage);
      else if (i >= 0 && !(debut === fin && carte[debut] && !carte[debut - 1])) plage.setStart(carte[i].noeud, carte[i].decalage + 1);
      else if ((i = apres(debut)) < carte.length) plage.setStart(carte[i].noeud, carte[i].decalage);
      else return false;
      if (debut === fin) {
        plage.collapse(true);
      } else if (carte[fin - 1]) {
        plage.setEnd(carte[fin - 1].noeud, carte[fin - 1].decalage + 1);
      } else {
        // Se termine sur un saut de ligne : on va jusqu'au texte suivant.
        const j = apres(fin);
        if (j < carte.length) plage.setEnd(carte[j].noeud, carte[j].decalage);
        else plage.collapse(true);
      }
      const selection = document.getSelection();
      selection.removeAllRanges();
      selection.addRange(plage);
      return true;
    }

    const comparable = (t) => t.replace(/[\s\u00a0]+/g, " ").trim();

    async function ecrireRiche(c, modifications) {
      c.element.focus({ preventScroll: true });
      // De la fin vers le début : les positions qui précèdent restent justes.
      for (const m of [...modifications].reverse()) {
        const { texte, carte } = lineariser(c.element); // l'éditeur a pu recréer ses nœuds
        const fin = m.debut + m.longueur;
        if (comparable(texte.slice(0, fin)) !== comparable(c.texte.slice(0, fin))) return false;
        if (!selectionner(carte, m.debut, fin)) return false;
        await pause(10); // laisse l'éditeur de la page voir la nouvelle sélection
        const lignes = m.texte.split("\n");
        if (lignes.length === 1) {
          saisir(m.texte);
        } else {
          if (m.longueur) document.execCommand("delete");
          lignes.forEach((ligne, i) => {
            if (i) document.execCommand("insertParagraph");
            if (ligne) saisir(ligne);
          });
        }
        await pause(5);
      }
      return true;
    }

    const erreur = (message) => ({ type: "erreur", message });

    async function remplacer(jeton, modifications) {
      if (!champ || champ.jeton !== jeton) return erreur("Le champ de texte n'est plus suivi.");
      if (!champ.element.isConnected) return erreur("Le champ de texte n'existe plus dans la page.");
      if (lire(champ) !== champ.texte) return erreur("Le champ de texte a changé entre-temps.");
      const attendu = appliquer(champ.texte, modifications);
      let reussi;
      if (champ.riche) {
        reussi =
          (await ecrireRiche(champ, modifications)) && comparable(lire(champ)) === comparable(attendu);
      } else {
        ecrireSimple(champ.element, attendu);
        await pause(20); // la page peut réagir et remettre l'ancienne valeur
        reussi = champ.element.value === attendu;
      }
      if (!reussi) return erreur("La page n'a pas accepté toutes les corrections : vérifiez le champ.");
      champ = null;
      return { type: "fait" };
    }

    browser.runtime.onMessage.addListener((message) => {
      if (message.type !== "panacee-remplacer") return undefined;
      return remplacer(message.jeton, message.modifications).catch((e) =>
        erreur("Erreur dans la page : " + e.message + ".")
      );
    });

    return { capturer };
  })();
}
