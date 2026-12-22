// SPDX-License-Identifier: GPL-3.0-or-later
"use strict";

// Relie la page à l'application : une fenêtre Panacée par onglet au plus.
const HOTE = "panacee";
const ouvertes = new Map(); // onglet -> port vers Panacée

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
  const cible = clic ? { tabId: onglet.id, frameIds: [clic.frameId] } : { tabId: onglet.id, allFrames: true };
  await browser.scripting.executeScript({ target: cible, files: ["champ.js"] });
  const reponses = await browser.scripting.executeScript({
    target: cible,
    func: (element) => window.panacee.capturer(element),
    args: [clic ? clic.targetElementId : null],
  });
  const resultats = reponses.filter((r) => r.result).map((r) => ({ ...r.result, cadre: r.frameId }));
  const trouve = resultats.find((r) => r.texte !== undefined && r.actif);
  if (trouve) return trouve;
  const refus = resultats.find((r) => r.refus && r.actif);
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
        ? "Firefox n'autorise pas les extensions sur cette page."
        : e.message
    );
    return;
  }

  const port = browser.runtime.connectNative(HOTE);
  ouvertes.set(onglet.id, port);
  browser.browserAction.setBadgeText({ tabId: onglet.id, text: "…" });

  port.onMessage.addListener(async (message) => {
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
    browser.browserAction.setBadgeText({ tabId: onglet.id, text: "" }).catch(() => {});
    if (port.error) {
      console.error("Panacée :", port.error.message);
      prevenir(
        /No such native application/i.test(port.error.message)
          ? "Panacée n'est pas reliée à Firefox. Ouvrez Panacée, puis Édition > Réglages > Connecteur Firefox > Activer."
          : "La liaison avec Panacée a été interrompue."
      );
    }
  });

  port.postMessage({
    type: "corriger",
    texte: champ.texte,
    titre: onglet.title || "",
    selection: champ.selection || undefined,
  });
}

browser.browserAction.onClicked.addListener((onglet) => corriger(onglet));

browser.commands.onCommand.addListener(async (nom) => {
  if (nom !== "corriger") return;
  const [onglet] = await browser.tabs.query({ active: true, currentWindow: true });
  if (onglet) corriger(onglet);
});

browser.menus.create({ id: "corriger", title: "Corriger avec Panacée", contexts: ["editable"] });
browser.menus.onClicked.addListener((info, onglet) => {
  if (info.menuItemId === "corriger") corriger(onglet, info);
});
