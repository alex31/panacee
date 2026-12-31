// SPDX-License-Identifier: GPL-3.0-or-later
"use strict";

// Relie Firefox ou Thunderbird à l'application : une fenêtre Panacée par onglet au plus.
// Dans Thunderbird, chaque fenêtre de rédaction est un onglet, et le message une page.
const HOTE = "panacee";
const courrier = Boolean(browser.composeAction);
const APPLICATION = courrier ? "Thunderbird" : "Firefox";
const bouton = courrier ? browser.composeAction : browser.browserAction;
const ouvertes = new Map(); // onglet -> port vers Panacée
const DEMARRAGE = 1000; // ms : trop court pour qu'une fenêtre s'ouvre et que quelqu'un la ferme

function prevenir(message) {
  browser.notifications.create({
    type: "basic",
    iconUrl: browser.runtime.getURL("panacee.svg"),
    title: "Panacée",
    message,
  });
}

// Trouve le champ actif, dans la page ou dans l'un de ses cadres.
async function capturer(onglet, clic) {
  const cible = clic && !courrier ? { tabId: onglet.id, frameIds: [clic.frameId] } : { tabId: onglet.id, allFrames: true };
  await browser.scripting.executeScript({ target: cible, files: ["champ.js"] });
  const reponses = await browser.scripting.executeScript({
    target: cible,
    func: (element, message) => window.panacee.capturer(element, message),
    args: [clic ? clic.targetElementId : null, courrier],
  });
  const resultats = reponses.filter((r) => r.result).map((r) => ({ ...r.result, cadre: r.frameId }));
  const trouve = resultats.find((r) => r.texte !== undefined && r.actif);
  if (trouve) return trouve;
  const refus = resultats.find((r) => r.refus && r.actif);
  const panne = reponses.find((r) => r.error);
  if (!refus && panne) throw new Error("Erreur dans la page : " + (panne.error.message || panne.error));
  throw new Error(refus ? refus.refus : "Placez d'abord le curseur dans un champ de texte.");
}

async function corriger(onglet, clic = null) {
  if (ouvertes.has(onglet.id)) {
    prevenir("Une fenêtre Panacée est déjà ouverte pour cet onglet.");
    return;
  }
  ouvertes.set(onglet.id, null); // réservé dès maintenant : la suite est asynchrone
  let champ;
  try {
    champ = await capturer(onglet, clic);
  } catch (e) {
    ouvertes.delete(onglet.id);
    prevenir(
      /Missing host permission|cannot be scripted/i.test(e.message)
        ? `${APPLICATION} n'autorise pas les extensions sur cette page.`
        : e.message
    );
    return;
  }

  const depart = performance.now();
  let muet = true; // Panacée n'a encore rien envoyé
  const port = browser.runtime.connectNative(HOTE);
  ouvertes.set(onglet.id, port);
  bouton.setBadgeText({ tabId: onglet.id, text: "…" });

  port.onMessage.addListener(async (message) => {
    muet = false;
    if (message.type !== "remplacer") return;
    let reponse;
    try {
      reponse = await browser.tabs.sendMessage(
        onglet.id,
        { type: "panacee-remplacer", jeton: champ.jeton, modifications: message.modifications },
        { frameId: champ.cadre }
      );
    } catch {
      reponse = { type: "erreur", message: "La page a été fermée ou rechargée." };
    }
    port.postMessage(reponse || { type: "erreur", message: "La page n'a pas répondu." });
  });

  port.onDisconnect.addListener(() => {
    ouvertes.delete(onglet.id);
    bouton.setBadgeText({ tabId: onglet.id, text: "" }).catch(() => {});
    if (port.error) {
      console.error("Panacée :", port.error.message);
      prevenir(
        /No such native application/i.test(port.error.message)
          ? `Panacée n'est pas reliée à ${APPLICATION}. Ouvrez Panacée, puis Édition > Réglages > Firefox et Thunderbird > Activer.`
          : "La liaison avec Panacée a été interrompue."
      );
    } else if (muet && performance.now() - depart < DEMARRAGE) {
      // Un programme que le système refuse de lancer (AppArmor) n'est pas signalé comme une erreur.
      prevenir(
        `Panacée n'a pas démarré. Le système interdit peut-être à ${APPLICATION} de la lancer (profil AppArmor), ou Panacée est à réinstaller.`
      );
    }
  });

  port.postMessage({
    type: "corriger",
    application: APPLICATION,
    texte: champ.texte,
    titre: onglet.title || "",
    selection: champ.selection || undefined,
  });
}

bouton.onClicked.addListener((onglet) => corriger(onglet));

browser.commands.onCommand.addListener(async (nom) => {
  if (nom !== "corriger") return;
  const [onglet] = await browser.tabs.query({ active: true, currentWindow: true });
  if (onglet && (!courrier || onglet.type === "messageCompose")) corriger(onglet);
});

browser.menus.create({ id: "corriger", title: "Corriger avec Panacée", contexts: [courrier ? "compose_body" : "editable"] });
browser.menus.onClicked.addListener((info, onglet) => {
  if (info.menuItemId === "corriger") corriger(onglet, info);
});
