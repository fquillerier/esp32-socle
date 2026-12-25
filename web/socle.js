// Application commune des appareils (socle). L'appareil ajoute ses vues, son menu et son script ; il dispose de
// SOCLE (navigation, API, état du module) et des petits outils ci-dessous.
"use strict";
const $ = id => document.getElementById(id);
const esc = s => String(s == null ? "" : s).replace(/[&<>"']/g, c => ({"&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;"}[c]));
const pad = (n, l) => String(n).padStart(l || 2, "0");
const f1 = v => v == null ? "—" : (Math.round(v * 10) / 10).toFixed(1).replace(".", ",");
const plural = (n, m) => n + " " + m + (n > 1 ? "s" : "");
function dureeTxt(s) { s = Math.max(0, Math.round(s)); return s < 120 ? s + " s" : s < 7200 ? Math.round(s / 60) + " min" : s < 172800 ? Math.round(s / 3600) + " h" : Math.round(s / 86400) + " j"; }
function heureTxt(e) { if (!e) return "—"; const d = new Date(e * 1000); return d.toLocaleDateString("fr-FR", {day: "numeric", month: "short"}) + " " + pad(d.getHours()) + ":" + pad(d.getMinutes()); }
// Courbe commune (SVG), reprise des radiateurs (0.23) pour tous les appareils (spa, radiateurs…). Temps en minutes
// Unix (heure Unix / 60). courbe(series, o) renvoie le code SVG à placer dans la page.
//  series : [{pts: [[minute, valeur|null], …], couleur: "var(--accent)",
//             consigne: [[minute, valeur|null], …] (marches en pointillé, facultatif),
//             chauffe: [[minute, 0..100], …] (bandeau orange en bas, facultatif)}]
//  o : {h: 190 (hauteur), heures: 24, maintenant: minute de fin (par défaut l'heure du téléphone), axes: true,
//       unite: "°", trou: 30 (minutes sans point : la ligne est coupée), min, max (bornes forcées), vide: "texte"}
// Une valeur null coupe aussi la ligne (mesure inconnue, comme « ---- » sur le spa).
function courbe(series, o) {
  o = o || {};
  const W = 360, H = o.h || 190, axes = o.axes !== false, L = axes ? 30 : 4, B = axes ? 20 : 6, T = 6;
  const heures = o.heures || 24, fin = o.maintenant || Math.floor(Date.now() / 60000), x0 = fin - heures * 60;
  const trou = o.trou || 30, unite = o.unite == null ? "°" : o.unite;
  let lo = Infinity, hi = -Infinity;
  const borne = v => { if (v != null && isFinite(v)) { lo = Math.min(lo, v); hi = Math.max(hi, v); } };
  series.forEach(se => { (se.pts || []).forEach(p => p[0] >= x0 && borne(p[1])); (se.consigne || []).forEach(p => p[0] >= x0 && borne(p[1])); });
  if (o.min != null) lo = o.min;
  if (o.max != null) hi = o.max;
  if (!(lo <= hi)) { lo = 15; hi = 22; }
  lo = Math.floor(lo - 0.5); hi = Math.ceil(hi + 0.5);
  const x = m => L + (W - L - 4) * Math.min(1, Math.max(0, (m - x0) / (heures * 60)));
  const y = v => T + (H - T - B) * (1 - (v - lo) / (hi - lo));
  let g = '<svg class="courbe" viewBox="0 0 ' + W + " " + H + '" role="img">';
  if (axes) {
    for (let k = 0; k <= 3; k++) {
      const v = lo + (hi - lo) * k / 3, yy = y(v).toFixed(1);
      g += '<line x1="' + L + '" x2="' + W + '" y1="' + yy + '" y2="' + yy + '" stroke="var(--line)"/><text x="' + (L - 5) + '" y="' + (+yy + 4) + '" font-size="10" text-anchor="end" fill="var(--muted)">' + Math.round(v) + unite + "</text>";
    }
    const pas = heures <= 24 ? 6 : heures <= 48 ? 12 : 24;
    for (let m = Math.ceil(x0 / 60) * 60; m <= fin; m += 60) {
      const d = new Date(m * 60000), h = d.getHours();
      if (h % pas || (pas === 24 && h)) continue;
      const xx = x(m);
      if (xx > L + 10 && xx < W - 14) g += '<text x="' + xx.toFixed(1) + '" y="' + (H - 4) + '" font-size="10" text-anchor="middle" fill="var(--muted)">' + (pas === 24 ? pad(d.getDate()) + "/" + pad(d.getMonth() + 1) : pad(h) + ":00") + "</text>";
    }
  }
  // Trace une suite de points en coupant aux valeurs inconnues et aux trous de plus de `trou` minutes ; `marches` :
  // chaque valeur tient jusqu'au point suivant (consigne).
  const trace = (pts, marches) => {
    let d = "", prec = null;
    pts.forEach((p, i) => {
      if (p[0] < x0 || p[1] == null) { prec = null; return; }
      const xx = x(p[0]).toFixed(1), yy = y(p[1]).toFixed(1);
      d += (prec && p[0] - prec[0] <= trou ? "L" : "M") + xx + " " + yy;
      const suiv = pts[i + 1];
      if (marches && suiv && suiv[0] - p[0] <= trou) d += "L" + x(suiv[0]).toFixed(1) + " " + yy;
      prec = p;
    });
    return d;
  };
  series.forEach(se => {
    const c = se.chauffe || [];
    c.forEach((p, i) => {
      if (!i || !(p[1] > 0) || p[0] < x0 || p[0] - c[i - 1][0] > trou) return;
      const xa = x(c[i - 1][0]);
      g += '<rect x="' + xa.toFixed(1) + '" y="' + (H - B - 5) + '" width="' + Math.max(1, x(p[0]) - xa).toFixed(1) + '" height="5" fill="var(--warm)" opacity="' + (0.35 + Math.min(100, p[1]) / 160).toFixed(2) + '"/>';
    });
    const sp = se.consigne ? trace(se.consigne, true) : "";
    if (sp) g += '<path d="' + sp + '" fill="none" stroke="var(--muted)" stroke-width="1.3" stroke-dasharray="4 3"/>';
  });
  let rien = true;
  series.forEach(se => {
    const d = trace(se.pts || [], false);
    if (d) { rien = false; g += '<path d="' + d + '" fill="none" stroke="' + (se.couleur || "var(--accent)") + '" stroke-width="2.2" stroke-linejoin="round" stroke-linecap="round"/>'; }
  });
  if (rien && o.vide) g += '<text x="' + (W / 2) + '" y="' + (H / 2) + '" text-anchor="middle" font-size="13" fill="var(--muted)">' + esc(o.vide) + "</text>";
  return g + "</svg>";
}
// Message bref, affiché selon sa longueur (3 à 9 s). action (facultatif) : {texte, faire, duree} ajoute un bouton.
function toast(m, action) {
  const t = $("toast"), fermer = () => { t.classList.remove("v", "act"); const b = t.querySelector("button"); if (b) b.remove(); };
  t.textContent = m; t.classList.toggle("act", !!action);
  if (action) {
    const b = document.createElement("button"); b.type = "button"; b.textContent = action.texte;
    b.onclick = () => { fermer(); action.faire(); };
    t.append(b);
  }
  t.classList.add("v"); clearTimeout(t._h);
  t._h = setTimeout(fermer, action ? action.duree || 8000 : Math.min(9000, Math.max(3000, 1500 + 60 * String(m).length)));
}
// Fenêtres du socle (connexion, confirmation) : le reste de la page est inactif, le focus entre dans la fenêtre et
// revient ensuite où il était.
function ouvrirFenetre(ov, cible) {
  if (!ov.classList.contains("v")) ov._retour = document.activeElement;
  ov.classList.add("v"); $("main").inert = true; setTimeout(() => cible.focus(), 50);
}
function fermerFenetre(ov) {
  if (!ov.classList.contains("v")) return;
  ov.classList.remove("v"); $("main").inert = !!document.querySelector(".cxov.v");
  const r = ov._retour; ov._retour = null;
  if (r && r !== document.body && r.isConnected) r.focus({preventScroll: true});
}

const SOCLE = {
  demo: /[?&]demo\b/.test(location.search),
  vue: "home", module: null, enLigne: false,
  onglets: {home: "home", hist: "hist", plus: "plus"},
  surVue: {},          // id de vue -> fonction appelée à l'ouverture
  demoAppareil: null,  // (chemin, paramètres) -> réponse simulée de l'API de l'appareil
  // Une vue de l'appareil : son onglet (home, hist ou plus) et ce qu'il faut faire à l'ouverture.
  ajouterVue(id, onglet, ouverture) { this.onglets[id] = onglet; if (ouverture) this.surVue[id] = ouverture; },
};

// ---------- API
async function api(chemin, opt) {
  if (SOCLE.demo) return demoApi(chemin, opt);
  // Installation en cours : les lectures de fond attendent, chaque connexion prend de la mémoire au module.
  if (Date.now() < SOCLE.pauseMaj && !(opt && opt.method === "POST") && chemin !== "/api/maj") throw new Error(503);
  // En-tête X-Socle : le module refuse toute action (POST) qui ne vient pas de l'application (protection CSRF).
  const o = Object.assign({cache: "no-store"}, opt || {});
  o.headers = Object.assign({"X-Socle": "1"}, o.headers || {});
  // Délai de 10 s (60 s pour un envoi de fichier) : le serveur du module traite une requête à la fois ; une
  // réponse perdue (Wi-Fi, module occupé) bloquait sinon la page jusqu'au délai du navigateur (une minute ou plus),
  // et avec elle toutes les lectures suivantes (Espion vide, puis figé).
  const ctl = typeof AbortController !== "undefined" ? new AbortController() : null;
  const delai = ctl ? setTimeout(() => ctl.abort(), o.body ? 60000 : 10000) : 0;
  if (ctl && !o.signal) o.signal = ctl.signal;
  let r;
  try { r = await fetch(chemin, o); SOCLE.liaison(true); return await lireReponse(r, o); }
  catch (e) { if (!r) SOCLE.liaison(false); throw e; }
  finally { clearTimeout(delai); }
}
SOCLE.pauseMaj = 0;  // jusqu'à quand les lectures de fond attendent (installation en cours)
// Liaison avec le module, d'après chaque requête (l'appareil appelle aussi SOCLE.liaison pour les siennes). Sans
// réponse depuis 8 s : les vues qui commandent l'appareil (vuesCommande) sont grisées et leurs boutons ne partent plus.
SOCLE.vuesCommande = ["home"];
SOCLE.injoignable = false;
SOCLE.luA = 0;                 // dernière réponse du module
SOCLE.essaisDepuis = Date.now();  // ouverture de la page ou retour au premier plan : le délai repart de là
SOCLE.liaison = ok => {
  if (ok) SOCLE.luA = Date.now();
  const inj = !ok && (SOCLE.injoignable || Date.now() - Math.max(SOCLE.luA, SOCLE.essaisDepuis) > 8000);
  if (inj === SOCLE.injoignable) return;
  SOCLE.injoignable = inj; SOCLE.enLigne = !inj;
  SOCLE.vuesCommande.forEach(v => $("v-" + v).classList.toggle("fige", inj));
  afficherModule();
};
window.addEventListener("click", e => {
  if (!SOCLE.injoignable) return;
  const t = e.target.closest("button,input,select");
  if (!t || !t.closest(".view.fige") || t.closest("[data-go]")) return;
  e.preventDefault(); e.stopPropagation(); toast("Module injoignable : commande non envoyée");
}, true);
async function lireReponse(r, o) {
  // Session absente ou expirée : lecture seule. La connexion ne s'ouvre que pour une action (jamais pour une lecture
  // de fond, qui viderait le champ pendant la saisie), et jamais si elle est déjà ouverte.
  if (r.status === 401) { SOCLE.connecte = false; majVerrou(); if (o.method === "POST" && !$("cx-ov").classList.contains("v")) connexion(); throw new Error(401); }
  if (r.status === 503) { SOCLE.pauseMaj = Date.now() + 10000; if (!SOCLE._occupeToast || Date.now() - SOCLE._occupeToast > 30000) { SOCLE._occupeToast = Date.now(); toast("Mise à jour en cours : le module répondra dans une minute"); } throw new Error(503); }
  if (!r.ok) throw new Error(r.status);
  return r.json();
}
// POST d'une action : affiche l'erreur éventuelle, sinon `okMsg`. Renvoie vrai si accepté.
async function post(chemin, params, okMsg) {
  const q = params ? "?" + Object.entries(params).map(([k, v]) => k + "=" + encodeURIComponent(v)).join("&") : "";
  try {
    const r = await api(chemin + q, {method: "POST"});
    if (r.ok === false) { toast(r.error || "refusé"); return false; }
    if (okMsg) toast(okMsg);
    return true;
  } catch (e) { toast("Module injoignable"); return false; }
}

// ---------- connexion : sans session, l'accueil est en lecture seule ; toute action ou autre onglet la demande.
SOCLE.connecte = true;
// Accueil du moment : celui de l'appareil, ou la page réduite du mode production.
function accueil() { return SOCLE.enProduction ? "prod" : "home"; }
function verrouille() { return !SOCLE.demo ? !!(SOCLE.module && SOCLE.module.auth && !SOCLE.connecte) : !!(SOCLE._d && SOCLE._d.auth && !SOCLE._d.cx); }
function majVerrou() {
  const v = verrouille();
  document.body.classList.toggle("verrou", v);
  if (v && SOCLE.vue !== accueil()) show(accueil());
}
let CX_REPRISE = null;
function connexion(reprise) {
  CX_REPRISE = reprise || null;
  $("cx-err").textContent = ""; $("cx-mdp").value = "";
  ouvrirFenetre($("cx-ov"), $("cx-mdp"));
}
function fermerConnexion() { fermerFenetre($("cx-ov")); CX_REPRISE = null; }
$("cx-btn").onclick = () => connexion();
$("cx-non").onclick = fermerConnexion;
$("cx-ov").addEventListener("click", e => { if (e.target === $("cx-ov")) fermerConnexion(); });
$("cx-form").onsubmit = async e => {
  e.preventDefault();
  const m = $("cx-mdp").value; if (!m) return;
  $("cx-ok").disabled = true;
  try {
    let r;
    if (SOCLE.demo) { r = m === "demo1234" ? {ok: true} : {ok: false, error: "mot de passe incorrect (démo : demo1234)"}; if (r.ok) SOCLE._d.cx = true; }
    else r = await api("/api/connexion?mdp=" + encodeURIComponent(m), {method: "POST"});
    if (r.ok === false) { $("cx-err").textContent = r.error[0].toUpperCase() + r.error.slice(1) + "."; return; }
    SOCLE.connecte = true; const k = CX_REPRISE; fermerConnexion();
    majVerrou(); await chargerModule(); toast("Connecté pour 10 jours");
    if (k) k.click();
  } catch (x) { $("cx-err").textContent = "Module injoignable."; }
  finally { $("cx-ok").disabled = false; }
};
// Clic sur un élément actif alors que l'appareil n'est pas connecté : on demande le mot de passe, puis on reprend le
// clic. Seuls l'onglet Accueil, l'actualisation et la fenêtre de connexion restent libres.
window.addEventListener("click", e => {
  if (!verrouille()) return;
  const t = e.target.closest("a,button,input,select,label,summary,[data-go],[data-tab],[data-room],[data-p],[data-m],[data-edit],.tile,.mini,.dev,[role=button],[onclick]");
  if (!t || t.closest("#cx-ov,#cx-btn,#rfBtn,.tabs a[data-tab=home]")) return;
  e.preventDefault(); e.stopPropagation(); connexion(t);
}, true);

// Retour au premier plan (icône de l'écran d'accueil, onglet repris) : on relit tout de suite le module, et
// l'appareil relit son état par SOCLE.surReprise(fn), au lieu d'attendre le prochain tour (jusqu'à 10 s).
SOCLE.reprises = [];
SOCLE.surReprise = (fn) => SOCLE.reprises.push(fn);
document.addEventListener("visibilitychange", () => {
  if (document.hidden) return;
  if (SOCLE.vue === "home" && SOCLE.module) afficherMeteo(SOCLE.module.meteo);
  SOCLE.horsDepuis = 0;  // le délai du bandeau repart du retour au premier plan
  SOCLE.essaisDepuis = Date.now();
  chargerModule();
  SOCLE.reprises.forEach((fn) => { try { fn(); } catch (e) {} });
});

// ---------- thème
function appliquerTheme() {
  let t = "auto"; try { t = localStorage.getItem("theme") || "auto"; } catch (e) {}
  const sombre = t === "dark" || (t === "auto" && matchMedia("(prefers-color-scheme: dark)").matches);
  document.documentElement.classList.toggle("dark", sombre);
  document.documentElement.dataset.theme = sombre ? "dark" : "light";
  document.querySelectorAll("#theme button").forEach(b => b.classList.toggle("sel", b.dataset.t === t));
  $("p-appli").textContent = t === "auto" ? "Automatique" : t === "dark" ? "Sombre" : "Clair";
}
matchMedia("(prefers-color-scheme: dark)").addEventListener("change", appliquerTheme);
$("theme").onclick = e => { const b = e.target.closest("button"); if (!b) return; try { localStorage.setItem("theme", b.dataset.t); } catch (x) {} appliquerTheme(); };

// ---------- navigation
Object.assign(SOCLE.onglets, {maj: "plus", reseau: "plus", wifi: "plus", ha: "plus", secu: "plus", appli: "plus", module: "plus", journal: "plus"});
function show(v) {
  if (!$("v-" + v)) v = "home";
  if (SOCLE.enProduction && !["maj", "wifi", "ha"].includes(v)) v = "prod";
  SOCLE.vue = v;
  document.querySelectorAll(".view").forEach(s => s.classList.toggle("on", s.id === "v-" + v));
  document.querySelectorAll(".tabs a").forEach(a => {
    const act = a.dataset.tab === (SOCLE.onglets[v] || "home");
    a.classList.toggle("act", act);
    if (act) a.setAttribute("aria-current", "page"); else a.removeAttribute("aria-current");
  });
  scrollTo(0, 0);
  afficherModule();
  const f = {maj: chargerMaj, reseau: chargerWifi, wifi: chargerWifi, ha: chargerMqtt, prod: chargerProduction, journal: chargerJournal, module: chargerJournalMini, appli: chargerMeteo}[v];
  if (f) f(true);
  if (SOCLE.surVue[v]) SOCLE.surVue[v]();
}
document.querySelectorAll(".tabs a").forEach(a => a.onclick = () => show(a.dataset.tab));
document.addEventListener("click", e => { const g = e.target.closest("[data-go]"); if (g) { e.preventDefault(); show(g.dataset.go); } });
$("rfBtn").onclick = () => location.reload();

// ---------- état du module (en-tête, menu Plus, État du module)
async function chargerModule() {
  try { SOCLE.module = await api("/api/module"); SOCLE.enLigne = true; } catch (e) { if (!SOCLE.luA || SOCLE.injoignable) SOCLE.enLigne = false; }
  // Une page restée ouverte (onglet en mémoire) garde l'ancien code après une mise à jour : dès que le module
  // annonce une autre version que celle vue à l'ouverture, la page se recharge (une fois par version).
  const v = SOCLE.module && !SOCLE.demo ? SOCLE.module.version : null;
  if (v && v === majAttendue()) {  // la version installée depuis ce téléphone tourne : étape « Mise à jour réussie »
    try { localStorage.removeItem("majVer"); } catch (e) {}
    SOCLE.majOk = true; toast("Mise à jour réussie : version " + v); setTimeout(() => show("maj"), 0);
  }
  if (v) {
    if (!SOCLE.versionPage) SOCLE.versionPage = v;
    else if (v !== SOCLE.versionPage) {
      let deja = false;
      try { deja = sessionStorage.getItem("socleRecharge") === v; sessionStorage.setItem("socleRecharge", v); } catch (e) {}
      if (!deja) { location.reload(); return; }
    }
  }
  if (SOCLE.module && !SOCLE.demo) SOCLE.connecte = SOCLE.module.connecte !== false;
  if (SOCLE.module) reglerProduction(SOCLE.module.production === true);
  majVerrou();
  afficherModule();
}
function afficherModule() {
  const m = SOCLE.module;
  $("dot").style.background = SOCLE.enLigne ? "var(--good,#1f8a4c)" : "var(--muted)";
  $("conn").textContent = SOCLE.enLigne ? "En ligne" : "Hors ligne";
  // Module injoignable : bandeau avec l'heure des valeurs, puis, après 30 s page visible, quoi faire. Pas de rechargement automatique, qui remplacerait une page
  // encore capable de se rétablir par l'écran d'erreur d'iOS si le module est vraiment injoignable.
  if (SOCLE.enLigne || document.hidden) SOCLE.horsDepuis = 0;
  else if (!SOCLE.horsDepuis) SOCLE.horsDepuis = Date.now();
  const lu = SOCLE.luA ? new Date(SOCLE.luA) : null;
  // La page « Changer de réseau » le dit elle-même : recharger y effacerait la saisie.
  const txt = !SOCLE.injoignable || SOCLE.vue === "wifi" ? "" : "Module injoignable." +
    (lu ? " Valeurs de " + (lu.toDateString() === new Date().toDateString() ? pad(lu.getHours()) + ":" + pad(lu.getMinutes()) : heureTxt(SOCLE.luA / 1000)) + ", commandes en pause." : "") +
    (SOCLE.horsDepuis && Date.now() - SOCLE.horsDepuis > 30000 ? " Touchez ⟳ pour recharger, ou fermez puis rouvrez l'appli depuis son icône." : "");
  if ($("horsLigne").textContent !== txt) $("horsLigne").textContent = txt;
  $("horsLigne").classList.toggle("show", !!txt);
  if (SOCLE.vue === "wifi") dessinerWifi();
  const d = new Date(); $("clk").textContent = SOCLE.enLigne ? pad(d.getHours()) + ":" + pad(d.getMinutes()) : "--:--";
  if (!m) return;
  afficherProduction(m);
  $("title").textContent = m.titre; document.title = m.titre;
  afficherMeteo(m.meteo);
  const u = m.maj || {}, nouv = u.derniere && cmpVersions(u.derniere, m.version) > 0;
  $("p-maj").innerHTML = nouv ? '<span class="w">' + esc(m.version) + " → " + esc(u.derniere) + "</span>" : esc(m.version);
  $("p-dot").classList.toggle("hide", !nouv);
  $("p-module").textContent = "en marche depuis " + dureeTxt(m.uptime);
  $("p-reseau").textContent = m.wifi && m.wifi.ssid ? m.wifi.ssid : "non connecté";
  $("p-ha").textContent = !m.mqtt || !m.mqtt.actif ? "Désactivé" : m.mqtt.connecte ? "Connecté" : "Non connecté";
  $("p-secu").textContent = m.auth ? "Mot de passe défini" : "À définir";
  $("se-sess").hidden = !m.auth; $("se-n").textContent = plural(m.sessions || 0, "appareil") + " connecté" + ((m.sessions || 0) > 1 ? "s" : "") + " (10 au plus ; inutilisé 10 jours : déconnecté).";
  $("se-st").textContent = m.auth ? "Défini" : "Aucun"; $("se-st").className = "cst" + (m.auth ? " ok" : "");
  $("mo-ver").textContent = m.version;
  $("mo-up").textContent = dureeTxt(m.uptime);
  $("mo-raison").textContent = m.raison || "—";
  $("mo-n").textContent = m.demarrages;
  const pct = m.tas_total ? Math.round(100 * (1 - m.tas / m.tas_total)) : 0;
  $("mo-mem").style.width = pct + "%";
  // Santé de la mémoire : le minimum atteint depuis le démarrage (c'est lui qui annonce un plantage), pas le plus
  // grand bloc libre (qui ne compte plus que pour une mise à jour, et celle-ci redémarre le module s'il manque).
  $("mo-memst").textContent = m.tas_min >= 30720 ? "bonne" : m.tas_min >= 15360 ? "juste" : "basse";
  $("mo-memtxt").textContent = Math.round(m.tas / 1024) + " Ko libres (minimum " + Math.round(m.tas_min / 1024) + " Ko), plus grand bloc " + Math.round(m.bloc / 1024) + " Ko";
}
$("mo-reboot").onclick = () => { if (confirm("Redémarrer le module ? Les réglages sont gardés.")) post("/api/redemarrer", null, "Redémarrage…"); };

function cmpVersions(a, b) {
  const x = String(a).replace(/^v/, "").split("."), y = String(b).replace(/^v/, "").split(".");
  for (let i = 0; i < 4; i++) { const p = +(x[i] || 0), q = +(y[i] || 0); if (p !== q) return p < q ? -1 : 1; }
  return 0;
}

// ---------- mise à jour
let REL = null;
function notesMd(t) {
  return "<ul>" + esc(t || "").split(/\n/).reduce((a, l) => { if (/^\s*- /.test(l)) a.push(l.replace(/^\s*- /, "")); else if (a.length && l.trim() && !/^[#A-Z]/.test(l.trim())) a[a.length - 1] += " " + l.trim(); return a; }, [])
    .map(l => "<li>" + l.replace(/\*\*(.+?)\*\*/g, "<b>$1</b>").replace(/`(.+?)`/g, "<code>$1</code>") + "</li>").join("") + "</ul>";
}
async function chargerMaj(force) {
  let u; try { u = await api("/api/maj"); }
  catch (e) { if (majAttendue()) setTimeout(() => SOCLE.vue === "maj" && chargerMaj(false), 5000); return; }  // le module redémarre
  SOCLE.majEtat = u;
  if (String(u.etat).startsWith("erreur")) try { localStorage.removeItem("majVer"); } catch (e) {}
  SOCLE.pauseMaj = u.etat === "telechargement" ? Date.now() + 10000 : 0;
  if (!REL || force) {
    try {
      const r = await fetch("https://api.github.com/repos/" + u.depot + "/releases?per_page=30");
      if (r.ok) REL = (await r.json()).filter(x => /^v\d/.test(x.tag_name) && !x.draft && !x.prerelease);
    } catch (e) { REL = REL || []; }
  }
  afficherMaj();
  if (u.etat === "telechargement" || majAttendue()) setTimeout(() => SOCLE.vue === "maj" && chargerMaj(false), u.etat === "telechargement" ? 5000 : 3000);
}
// Étapes d'une installation lancée depuis ce téléphone (0.24.0, comme sur le spa) : la version visée est gardée
// le temps de l'installation, pour reconnaître l'arrivée de la nouvelle version après le redémarrage.
function majAttendue() { try { return localStorage.getItem("majVer") || ""; } catch (e) { return ""; } }
function etapesMaj(u) {
  const v = majAttendue(), pct = Math.max(0, u.progression || 0);
  let cur = -1;
  if (SOCLE.majOk) cur = 5;
  else if (u.etat === "fait" || u.etat === "redemarrage") cur = 3;
  else if (u.etat === "telechargement") cur = pct >= 100 ? 2 : 1;
  else if (v && v !== u.version && !String(u.etat).startsWith("erreur")) cur = 0;
  const L = ["Préparation : le module redémarre", "Téléchargement depuis GitHub" + (cur === 1 ? " : " + pct + " %" : ""), "Vérification et écriture", "Redémarrage du module", "Mise à jour réussie"];
  $("u-etapes").classList.toggle("hide", cur < 0);
  $("u-etapes").innerHTML = cur < 0 ? "" : L.map((n, i) => '<li class="' + (i < cur ? "done" : i === cur ? "cur" : "") + '"><i>' + (i < cur ? "✓" : i + 1) + "</i>" + esc(n) + "</li>").join("");
}
function afficherMaj() {
  const u = SOCLE.majEtat; if (!u) return;
  etapesMaj(u);
  const rels = REL || [], cur = u.version;
  // La plus récente : celle de la liste GitHub (lue par le téléphone) ou celle vue par le module (son manifeste).
  let derV = rels[0] ? rels[0].tag_name.slice(1) : "";
  if (u.derniere && (!derV || cmpVersions(u.derniere, derV) > 0)) derV = u.derniere;
  const nouv = derV && cmpVersions(derV, cur) > 0, enCours = u.etat === "telechargement" || u.etat === "fait";
  const der = {tag_name: "v" + derV};
  const c = $("u-card"); c.classList.toggle("wait", !REL && !u.verifieA && !enCours); c.classList.toggle("ok", !nouv && !enCours && (!!REL || !!u.verifieA)); c.classList.toggle("av", !!nouv);
  const connu = !!REL || !!u.verifieA;
  $("u-ic").textContent = enCours ? "↓" : nouv ? "↑" : connu ? "✓" : "…";
  $("u-titre").textContent = enCours ? "Installation en cours…" : nouv ? "Nouvelle version disponible" : connu ? "Le module est à jour" : "Recherche d'une mise à jour…";
  $("u-ver").textContent = nouv || enCours ? (der ? der.tag_name.slice(1) : cur) : cur;
  $("u-txt").textContent = "Installée : " + cur;
  const rel = rels.find(x => x.tag_name === "v" + (nouv ? der.tag_name.slice(1) : cur));
  $("u-notes").classList.toggle("hide", !rel && !String(u.etat).startsWith("erreur"));
  $("u-notes").innerHTML = String(u.etat).startsWith("erreur") ? '<span style="color:var(--hi)">' + esc(u.etat.slice(7)) + "</span>" : enCours ? "Ne coupez pas le courant : le module redémarre tout seul." : rel ? notesMd(rel.body) : "";
  $("u-bar").classList.toggle("hide", !enCours); $("u-bari").style.width = Math.max(0, u.progression) + "%";
  $("u-inst").classList.toggle("hide", !nouv || enCours); $("u-inst").textContent = nouv ? "Installer la version " + der.tag_name.slice(1) : "";
  $("u-fichier").textContent = "…-" + u.variante + ".bin";
  const sel = $("u-sel"), anciennes = rels.filter(x => x.tag_name !== "v" + cur && cmpVersions(x.tag_name, u.min) >= 0);
  const cle = anciennes.map(x => x.tag_name).join();
  if (sel._k !== cle) { sel._k = cle; sel.innerHTML = anciennes.map(x => '<option value="' + esc(x.tag_name) + '">' + esc(x.tag_name.slice(1)) + " · " + new Date(x.published_at).toLocaleDateString("fr-FR") + "</option>").join(""); }
  $("u-anc").style.display = anciennes.length ? "" : "none";
}
// Le module lit lui-même le manifeste de la version choisie (adresse et empreinte SHA-256).
async function installerRel(rel, force) {
  try { localStorage.setItem("majVer", rel.tag_name.slice(1)); } catch (e) {}
  if (await post("/api/maj/installer", {ver: rel.tag_name.slice(1), force: force ? 1 : 0}, "Le module redémarre, puis installe la version (1 à 2 min)")) chargerMaj(false);
}
$("u-inst").onclick = () => { const v = $("u-ver").textContent, r = {tag_name: "v" + v}; if (v && confirm("Installer la version " + r.tag_name.slice(1) + " ? Le module redémarre ensuite.")) installerRel(r, false); };
// La liste est lue par le téléphone : le module n'ouvre pas de connexion chiffrée pour une simple recherche.
$("u-verif").onclick = () => { toast("Recherche sur GitHub…"); chargerMaj(true); };
$("u-anc-go").onclick = async () => {
  const r = (REL || []).find(x => x.tag_name === $("u-sel").value); if (!r) return;
  if (!confirm("Installer la version " + r.tag_name.slice(1) + " ? Le module redémarre ensuite.")) return;
  installerRel(r, true);
};
$("u-file").onchange = () => { $("u-send").disabled = !$("u-file").files.length; };
$("u-send").onclick = () => {
  const f = $("u-file").files[0]; if (!f) return;
  if (!/\.bin$/i.test(f.name)) { toast("Choisissez un fichier .bin"); return; }
  const fd = new FormData(); fd.append("update", f, f.name); const x = new XMLHttpRequest();
  x.upload.onprogress = e => { if (e.lengthComputable) $("u-filei").style.width = Math.round(e.loaded / e.total * 100) + "%"; };
  x.onload = () => { let ok = false; try { ok = JSON.parse(x.responseText).ok; } catch (e) {} $("u-sendst").textContent = ok ? "Installé : le module redémarre…" : "Refusé (" + x.status + ")"; if (ok) setTimeout(() => location.reload(), 15000); };
  x.onerror = () => { $("u-sendst").textContent = "Échec de l'envoi"; };
  $("u-sendst").textContent = "Envoi…"; $("u-send").disabled = true; x.open("POST", "/update"); x.setRequestHeader("X-Socle", "1"); x.send(fd);
};

// ---------- réseau Wi-Fi
const barres = r => { const n = r >= -60 ? 4 : r >= -67 ? 3 : r >= -75 ? 2 : 1; return '<span class="bars">' + [0, 1, 2, 3].map(k => '<i class="' + (k < n ? "on" : "") + '" style="height:' + (4 + 3 * k) + 'px"></i>').join("") + "</span>"; };
// Changer de réseau (0.31) : la saisie reste sur la page, sans attendre le module ; une recherche ou un envoi pendant une
// coupure est retenté tout seul.
const WIFI = {
  ouvert: null,   // réseau dont la saisie est ouverte ("" : nom saisi à la main, null : aucune)
  libre: false, nom: "", mdp: "", voir: false,  // réseau ouvert (sans mot de passe) et champs saisis
  recherche: null, envoi: null,  // demandes en cours
  erreur: "",     // code HTML de la dernière erreur
  liste: "", etat: "", minuterie: 0,
};
const attendre = ms => new Promise(ok => setTimeout(ok, ms));
async function chargerWifi() {
  clearTimeout(WIFI.minuterie);
  let w = null; try { w = await api("/api/wifi"); } catch (e) {}
  if (w) afficherWifi(w);
  dessinerWifi();
  const delai = !w ? 4000 : w.travail ? 4000 : w.recherche ? 1500 : 0;
  clearTimeout(WIFI.minuterie);
  if (delai) WIFI.minuterie = setTimeout(() => (SOCLE.vue === "wifi" || SOCLE.vue === "reseau") && chargerWifi(), delai);
}
function afficherWifi(w) {
  SOCLE.wifi = w;
  const c = !!w.ssid;
  $("w-st").textContent = c ? w.qualite : "non connecté"; $("w-st").className = "cst" + (c ? " ok" : "");
  $("w-cur").textContent = c ? w.ssid : "—";
  $("w-jauge").style.width = c ? Math.max(5, Math.min(100, (w.rssi + 90) / 40 * 100)) + "%" : "0";
  $("w-rssi").textContent = c ? w.rssi + " dBm" : "—";
  $("w-nom").textContent = "http://" + w.nom; $("w-ip").textContent = w.ip || "—";
  $("w-bssid").textContent = w.bssid || "—"; $("w-canal").textContent = w.canal || "—"; $("w-mac").textContent = w.mac || "—";
  if (SOCLE.module) $("w-pa").textContent = "« " + SOCLE.module.point_acces + " »";
}
function saisieWifi() {
  const e = WIFI.envoi, off = e ? " disabled" : "";
  return '<form class="wsaisie">' +
    (WIFI.ouvert === "" ? '<label for="w-ssid">Nom du réseau</label><div class="ch"><input type="text" id="w-ssid" maxlength="32" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" value="' + esc(WIFI.nom) + '"' + off + "></div>" : "") +
    (WIFI.libre ? '<p class="small">Réseau ouvert, sans mot de passe.</p>' :
      '<label for="w-mdp">' + (WIFI.ouvert === "" ? "Mot de passe (vide si le réseau est ouvert)" : "Mot de passe de " + esc(WIFI.ouvert)) + '</label><div class="ch"><input type="' + (WIFI.voir ? "text" : "password") + '" id="w-mdp" maxlength="63" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" value="' + esc(WIFI.mdp) + '"' + off + '><button type="button" class="voir" id="w-voir">' + (WIFI.voir ? "Masquer" : "Voir") + "</button></div>") +
    (!e ? '<button class="btn primary wide" id="w-go">' + (WIFI.erreur ? "Réessayer" : "Connecter le module") + "</button>" :
      e.recu ? '<button class="btn primary wide" disabled>Connexion en cours…</button>' : '<button type="button" class="btn wide" id="w-non">Annuler l\'envoi</button>') + "</form>";
}
// force : redessine même pendant une saisie (les champs sont remplis avec ce qui a été tapé).
function dessinerWifi(force) {
  const w = SOCLE.wifi || {}, vus = new Set([w.ssid]), autres = [];
  (w.reseaux || []).slice().sort((a, b) => b.rssi - a.rssi).forEach(n => { if (n.ssid && !vus.has(n.ssid)) { vus.add(n.ssid); autres.push(n); } });
  // Le réseau en cours de saisie reste dans la liste même si une nouvelle recherche ne le voit plus.
  if (WIFI.ouvert && !autres.some(n => n.ssid === WIFI.ouvert)) autres.push({ssid: WIFI.ouvert, ouvert: WIFI.libre});
  const cherche = !!(WIFI.recherche || w.recherche), saisie = WIFI.ouvert !== null, e = WIFI.envoi, attente = '<span class="wspin"></span>';
  const ligne = (n, nom) => '<div class="net" data-ssid="' + esc(n.ssid) + '" data-ouvert="' + (n.ouvert ? 1 : 0) + '" aria-expanded="' + (WIFI.ouvert === n.ssid) + '">' + (n.rssi ? barres(n.rssi) : "") +
    '<span class="nm">' + esc(nom) + "</span>" + (n.rssi ? '<span class="db">' + (n.ouvert ? "" : "🔒 ") + n.rssi + "</span>" : "") + '<span class="chev" aria-hidden="true">›</span></div>' + (WIFI.ouvert === n.ssid ? saisieWifi() : "");
  const h = (w.ssid ? '<div class="net cur">' + barres(w.rssi) + '<span class="nm">' + esc(w.ssid) + '</span><span class="tag">actuel</span></div>' : "") +
    (autres.length ? "" : '<p class="small">Aucun autre réseau trouvé pour l\'instant.</p>') + autres.map(n => ligne(n, n.ssid)).join("") + ligne({ssid: ""}, "Autre réseau : saisir son nom");
  const L = $("w-liste"), f = document.activeElement, dedans = L.contains(f);
  if (h !== WIFI.liste && (force || !(dedans && f.tagName === "INPUT"))) {
    WIFI.liste = h; L.innerHTML = h;
    if (dedans) { const b = $("w-go") || $("w-non"); if (b) b.focus({preventScroll: true}); }
  }
  const etat = e ? '<p class="wetat">' + attente + (e.recu ? "Connexion à " + esc(e.ssid) + " en cours… La page peut se couper une minute." : "En attente du module… Le changement partira dès qu'il répond. Gardez cette page ouverte.") + "</p>" :
    WIFI.erreur ? '<div class="wetat err">' + WIFI.erreur + "</div>" :
    SOCLE.injoignable ? '<p class="wetat hors">Module injoignable pour l\'instant. ' + (saisie ? "Continuez : votre saisie est gardée." : "Vous pouvez déjà choisir un réseau et taper son mot de passe.") + "</p>" :
    cherche ? '<p class="wetat">' + attente + "Recherche en cours…</p>" : "";
  if (etat !== WIFI.etat) { WIFI.etat = etat; $("w-etat").innerHTML = etat; }
  const b = $("w-chercher");
  b.classList.toggle("primary", !autres.length && !saisie && !cherche); b.classList.toggle("hide", !!e);
  b.disabled = cherche || w.travail > 0; b.textContent = cherche ? "Recherche en cours…" : "Rechercher les réseaux";
  $("w-dernier").textContent = (w.dernier && !WIFI.erreur ? (w.dernierOk ? "✓ " : "⚠ ") + w.dernier + " · " : "") + (w.rechercheA ? "Dernière recherche : " + heureTxt(w.rechercheA) : "");
}
// Demande une recherche, puis son résultat ; retente pendant 1 min si la liaison coupe.
$("w-chercher").onclick = async () => {
  const r = WIFI.recherche = {}, fin = Date.now() + 60000;
  let demandee = false, erreur = "Le module n'a pas répondu à la recherche.";
  WIFI.erreur = ""; dessinerWifi();
  while (Date.now() < fin) {
    try {
      if (!demandee) { await api("/api/wifi/scan", {method: "POST"}); demandee = true; await attendre(1200); }  // « occupé » : une recherche est déjà en cours
      const w = await api("/api/wifi"); afficherWifi(w);
      if (!w.recherche) { erreur = w.rechercheEchec ? "La recherche a échoué." : ""; break; }
      dessinerWifi();
    } catch (e) { if (e.message === "401") { erreur = ""; break; } }
    await attendre(1500);
  }
  WIFI.recherche = null;
  if (erreur && !WIFI.envoi) WIFI.erreur = "<b>" + erreur + "</b> Réessayez, ou saisissez le nom du réseau.";
  dessinerWifi();
};
function fermerSaisieWifi() { WIFI.ouvert = null; WIFI.nom = WIFI.mdp = ""; WIFI.voir = false; }
// Envoie le changement de réseau, puis attend son résultat. Sans réponse, réessaie pendant 2 min : l'état du module est
// relu avant chaque envoi, car la demande peut être arrivée alors que sa réponse s'est perdue.
async function envoyerWifi(ssid, pass) {
  const e = WIFI.envoi = {ssid, recu: false, tente: false}, signature = w => w.dernier + "|" + w.dernierA;
  let fin = Date.now() + 120000, avant = null, erreur = null;
  const recu = () => { e.recu = true; fin = Date.now() + 120000; dessinerWifi(true); };
  WIFI.erreur = ""; dessinerWifi(true);
  while (WIFI.envoi === e && Date.now() < fin) {
    try {
      const w = await api("/api/wifi");
      if (WIFI.envoi !== e) return;
      afficherWifi(w);
      if (avant === null) avant = signature(w);
      if (!e.recu && e.tente && (w.travail || w.ssid === ssid || signature(w) !== avant)) recu();
      if (e.recu && !w.travail) {
        if (w.ssid === ssid) { WIFI.envoi = null; fermerSaisieWifi(); toast("Module connecté à « " + ssid + " »"); dessinerWifi(true); return; }
        erreur = "<b>Connexion à " + esc(ssid) + " échouée.</b> " + (w.ssid ? "Le module est revenu sur " + esc(w.ssid) + ". " : "") + "Vérifiez le mot de passe, puis réessayez."; break;
      }
      if (!e.recu) {
        e.tente = true;
        const r = await api("/api/wifi/connect?ssid=" + encodeURIComponent(ssid) + "&pass=" + encodeURIComponent(pass), {method: "POST"});
        if (WIFI.envoi !== e) return;
        if (r.ok !== false) recu();
        else { e.tente = false; if (r.error !== "occupé") { erreur = "<b>Demande refusée :</b> " + esc(r.error || "raison inconnue") + "."; break; } }
      }
    } catch (x) { if (x.message === "401") { erreur = "<b>Connexion nécessaire.</b> Entrez le mot de passe du module, puis réessayez."; break; } }
    await attendre(2000);
  }
  if (WIFI.envoi !== e) return;
  WIFI.envoi = null;
  WIFI.erreur = erreur || "<b>Le module n'a pas répondu en 2 min.</b> Le changement n'est donc pas confirmé. Réessayez, ou passez par son propre Wi-Fi.<details><summary>Voir les étapes</summary><ol><li>Approchez-vous du module. Son Wi-Fi « " +
    esc(SOCLE.module ? SOCLE.module.point_acces : "…-Setup") + " » apparaît quand il a perdu son réseau depuis environ 5 min.</li><li>Rejoignez ce Wi-Fi depuis les réglages du téléphone.</li><li>Ouvrez http://192.168.4.1 et choisissez le réseau.</li></ol></details>";
  dessinerWifi(true);
}
$("w-liste").oninput = e => { if (e.target.id === "w-mdp") WIFI.mdp = e.target.value; else if (e.target.id === "w-ssid") WIFI.nom = e.target.value; };
$("w-liste").onclick = e => {
  if (e.target.id === "w-voir") { WIFI.voir = !WIFI.voir; dessinerWifi(true); return; }
  if (e.target.id === "w-non") {
    toast(WIFI.envoi.tente ? "Envoi arrêté ; le module a peut-être déjà reçu la demande" : "Envoi annulé");
    WIFI.envoi = null; dessinerWifi(true); return;
  }
  const n = e.target.closest(".net[data-ssid]"); if (!n || WIFI.envoi) return;
  const s = n.dataset.ssid, fermer = WIFI.ouvert === s;
  fermerSaisieWifi(); WIFI.erreur = "";
  if (!fermer) { WIFI.ouvert = s; WIFI.libre = n.dataset.ouvert === "1"; }
  dessinerWifi(true);
  const c = $("w-ssid") || $("w-mdp"); if (c) c.focus();
};
$("w-liste").onsubmit = e => {
  e.preventDefault();
  const ssid = WIFI.ouvert || WIFI.nom.trim(), pass = WIFI.libre ? "" : WIFI.mdp, cur = SOCLE.wifi && SOCLE.wifi.ssid;
  if (WIFI.envoi) return;
  if (!ssid) { toast("Nom du réseau nécessaire"); return; }
  if (WIFI.ouvert && !WIFI.libre && !pass) { toast("Mot de passe nécessaire"); return; }
  if (ssid === cur) { toast("Le module est déjà sur ce réseau"); return; }
  SOCLE.demander("Connecter le module à « " + ssid + " » ? La page sera coupée quelques secondes ; en cas d'échec, " + (cur ? "retour automatique à « " + cur + " »." : "retour automatique à l'ancien réseau."), () => envoyerWifi(ssid, pass));
};
$("w-oublier").onclick = () => { if (confirm("Oublier ce réseau ? Le module redémarre sur son point d'accès : il ne sera plus joignable à distance.")) post("/api/wifi/oublier", null, "Réseau oublié : le module redémarre"); };

// ---------- Home Assistant
async function chargerMqtt() {
  let q; try { q = await api("/api/mqtt"); } catch (e) { return; }
  $("ha-st").textContent = !q.actif ? "Désactivé" : q.connecte ? "Connecté" : "Non connecté"; $("ha-st").className = "cst" + (q.connecte ? " ok" : "");
  $("mq-actif").checked = q.actif; $("mq-hote").value = q.hote; $("mq-port").value = q.port; $("mq-tls").checked = q.tls; $("mq-util").value = q.util;
  $("mq-mdp").value = ""; $("mq-mdp").placeholder = q.aMdp ? "inchangé" : "";
  $("mq-err").textContent = q.erreur || ("Sujets : " + q.sujet + "/…, découverte sous " + q.prefixe + "/…");
}
$("mq-ok").onclick = async () => {
  const h = $("mq-hote").value.trim(); if ($("mq-actif").checked && !h) { toast("Adresse du serveur manquante"); return; }
  if (await post("/api/mqtt", {actif: $("mq-actif").checked ? 1 : 0, hote: h, port: +$("mq-port").value || 8883, tls: $("mq-tls").checked ? 1 : 0, util: $("mq-util").value.trim(), mdp: $("mq-mdp").value}, "Enregistré")) setTimeout(chargerMqtt, 3000);
};

// ---------- mode production (0.37) : proposé si l'appareil décrit, dans SOCLE.production, ce qui continue et ce qui
// s'arrête : {texte, continue: [...], arrete: [...]}. Le module redémarre et ne garde que v-prod, v-ha, v-wifi et v-maj.
function reglerProduction(oui) {
  if (oui === !!SOCLE.enProduction) return;
  SOCLE.enProduction = oui;
  try { oui ? localStorage.setItem("production", 1) : localStorage.removeItem("production"); } catch (e) {}
  document.body.classList.toggle("prod", oui);
  show(accueil());
}
function afficherProduction(m) {
  const P = SOCLE.production, q = m.mqtt || {}, w = m.wifi || {}, u = m.maj || {};
  $("pr-carte").hidden = !P || m.production !== false || !q.actif;
  if (!P) return;
  const liste = L => L.map(x => "<li>" + esc(x) + "</li>").join("");
  $("pr-oui").innerHTML = liste(P.continue); $("pr-non").innerHTML = liste(P.arrete);
  $("pr-actif").checked = m.production === true;
  $("pr-attente").hidden = true; $("pr-page").hidden = false;
  if (!SOCLE.enProduction) return;
  // Une coupure de moins d'une minute (redémarrage, reconnexion) n'est pas une panne.
  const installe = !!u.etat && !String(u.etat).startsWith("erreur");
  const depuis = q.echange == null ? m.uptime : q.echange, coupe = !q.connecte && depuis > 60 && !installe;
  const d = new Date(Date.now() - depuis * 1000), heure = depuis > 86400 ? heureTxt(d / 1000) : pad(d.getHours()) + ":" + pad(d.getMinutes());
  const etat = (id, texte, cl) => { $(id).textContent = texte; $(id).className = "cst " + cl; };
  $("pr-texte").textContent = P.texte;
  $("pr-mode").hidden = coupe; $("pr-coupe").hidden = !coupe;
  $("pr-coupetxt").textContent = "Liaison coupée depuis " + heure + ". Le programme continue. Pour régler l'appareil d'ici, rouvrez l'application complète.";
  etat("pr-ha", q.connecte ? "Connecté" : coupe ? "Coupé" : "Connexion…", q.connecte ? "ok" : coupe ? "warn" : "");
  $("pr-vu").textContent = q.echange == null ? "aucun" : coupe ? heure : "il y a " + (depuis < 120 ? depuis + " s" : dureeTxt(depuis));
  etat("pr-wifi", w.ssid ? "Connecté" : "Non connecté", w.ssid ? "ok" : "warn");
  $("pr-ssid").textContent = w.ssid || "—";
  $("pr-rssi").textContent = w.ssid ? w.rssi + " dBm, " + w.qualite : "—";
  const nouv = u.derniere && cmpVersions(u.derniere, m.version) > 0;
  etat("pr-maj", installe ? "En cours" : nouv ? u.derniere + " disponible" : "", nouv && !installe ? "warn" : "");
  $("pr-ver").textContent = m.version;
}
async function chargerProduction() {
  if (!SOCLE.module || verrouille()) return;
  try { $("pr-hote").textContent = (await api("/api/mqtt")).hote || "—"; } catch (e) {}
}
async function changerProduction(oui) {
  if (await post("/api/production", {actif: oui ? 1 : 0}, "Le module redémarre (environ 20 s)")) chargerModule();
}
$("pr-actif").onchange = e => {
  e.target.checked = false;  // coché quand le module l'a confirmé
  SOCLE.demander("Passer en mode production ?\nLe module redémarre. Les réglages se feront ensuite dans Home Assistant.", () => changerProduction(true));
};
document.querySelectorAll(".pr-quitter").forEach(b => b.onclick = () => SOCLE.demander("Quitter le mode production ?\nLe module redémarre et retrouve toutes ses pages.", () => changerProduction(false)));
// Le fichier prouve que le module répond : pas de fichier sans réponse.
$("pr-journal").onclick = async () => {
  try { SOCLE.module = await api("/api/module"); } catch (e) { toast("Module injoignable : journal non téléchargé"); return; }
  await JOURNAL.lire(); $("j-export").click();
};

// ---------- météo extérieure (relevée par le module ; le téléphone ne fait que chercher la ville)
const WX_ICONS = {
  sun: '<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M2 12h2M20 12h2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"/></svg>',
  moon: '<svg viewBox="0 0 24 24"><path d="M20 14.5A8 8 0 1 1 9.5 4a6.5 6.5 0 0 0 10.5 10.5z"/></svg>',
  cloud: '<svg viewBox="0 0 24 24"><path d="M7 18h10a4 4 0 0 0 0-8 6 6 0 0 0-11.5 1.5A3.3 3.3 0 0 0 7 18z"/></svg>',
  rain: '<svg viewBox="0 0 24 24"><path d="M7 14h10a4 4 0 0 0 0-8 6 6 0 0 0-11.5 1.5A3.3 3.3 0 0 0 7 14z"/><path d="M8 17l-1 3M12 17l-1 3M16 17l-1 3"/></svg>',
  snow: '<svg viewBox="0 0 24 24"><path d="M7 14h10a4 4 0 0 0 0-8 6 6 0 0 0-11.5 1.5A3.3 3.3 0 0 0 7 14z"/><path d="M8 18h.01M12 20h.01M16 18h.01"/></svg>',
  fog: '<svg viewBox="0 0 24 24"><path d="M4 9h16M4 13h16M6 17h12"/></svg>',
  storm: '<svg viewBox="0 0 24 24"><path d="M7 14h10a4 4 0 0 0 0-8 6 6 0 0 0-11.5 1.5A3.3 3.3 0 0 0 7 14z"/><path d="M12 14l-2 4h3l-2 4"/></svg>',
};
function wxIcone(c, jour) {
  if (c === 0) return jour ? "sun" : "moon";
  if (c === 45 || c === 48) return "fog";
  if ((c >= 51 && c <= 67) || (c >= 80 && c <= 82)) return "rain";
  if ((c >= 71 && c <= 77) || c === 85 || c === 86) return "snow";
  if (c >= 95) return "storm";
  return "cloud";
}
// Carte météo en bas de l'accueil (déplacée là au démarrage).
(() => { const h = $("v-home"), w = $("wx"); if (h && w) h.appendChild(w); })();
function libelleMeteo(c) {
  if (c === 0) return "Dégagé";
  if (c === 1 || c === 2) return "Partiellement nuageux";
  if (c === 3) return "Couvert";
  if (c === 45 || c === 48) return "Brouillard";
  if (c >= 51 && c <= 57) return "Bruine";
  if ((c >= 61 && c <= 67) || (c >= 80 && c <= 82)) return "Pluie";
  if ((c >= 71 && c <= 77) || c === 85 || c === 86) return "Neige";
  if (c >= 95) return "Orage";
  return "";
}
// Météo lue par le téléphone chez Open-Meteo (comme le spa) : le module ne garde que le lieu. Gardée 30 min
// sur ce téléphone pour ne pas relire à chaque actualisation.
const METEO_CACHE = 30 * 60 * 1000;
async function lireMeteo(me) {
  if (SOCLE.demo) return {t: 8.4, code: 3, jour: false, a: Date.now() - 600000};
  const cle = me.lat + "," + me.lon;
  let c = null; try { c = JSON.parse(localStorage.getItem("meteo") || "null"); } catch (e) {}
  if (c && c.cle === cle && Date.now() - c.a < METEO_CACHE) return c;
  if (SOCLE._meteoEnCours) return c && c.cle === cle ? c : null;
  SOCLE._meteoEnCours = true;
  try {
    const r = await fetch("https://api.open-meteo.com/v1/forecast?current=temperature_2m,weather_code,is_day&timezone=auto&latitude=" + encodeURIComponent(me.lat) + "&longitude=" + encodeURIComponent(me.lon));
    const d = await r.json(), cur = d && d.current;
    if (!cur || typeof cur.temperature_2m !== "number") throw new Error("réponse illisible");
    c = {cle, t: cur.temperature_2m, code: typeof cur.weather_code === "number" ? cur.weather_code : -1, jour: cur.is_day !== 0, a: Date.now()};
    try { localStorage.setItem("meteo", JSON.stringify(c)); } catch (e) {}
    SOCLE.meteoErreur = "";
    return c;
  } catch (e) {
    SOCLE.meteoErreur = "Open-Meteo injoignable depuis ce téléphone";
    return c && c.cle === cle && Date.now() - c.a < 5 * 3600 * 1000 ? c : null;
  } finally { SOCLE._meteoEnCours = false; }
}
async function afficherMeteo(me) {
  const actif = me && me.actif && me.lat;
  const w = actif ? await lireMeteo(me) : null;
  $("wx").classList.toggle("hide", !w);
  if (!w) return;
  const lib = libelleMeteo(w.code);
  $("wxIcon").innerHTML = WX_ICONS[wxIcone(w.code, w.jour)];
  $("wxTxt").innerHTML = "Extérieur : <b>" + f1(w.t) + " °C</b>" + (lib ? " · " + esc(lib) : "") + (me.ville ? " · " + esc(me.ville.split(",")[0]) : "");
}
SOCLE.meChoix = null;
async function chargerMeteo() {
  let me; try { me = await api("/api/meteo"); } catch (e) { return; }
  $("me-actif").checked = me.actif; $("me-ville").value = "";
  $("me-choix").innerHTML = "";
  SOCLE.meChoix = me.lat ? {ville: me.ville, lat: me.lat, lon: me.lon} : null;
  $("me-lieu").textContent = SOCLE.meChoix ? "Lieu : " + me.ville : "Aucune ville choisie.";
  const w = me.actif && me.lat ? await lireMeteo(me) : null;
  $("me-st").textContent = !me.actif ? "Désactivée" : w ? f1(w.t) + " °C" : SOCLE.meteoErreur ? "Erreur" : "En attente";
  $("me-st").className = "cst" + (w ? " ok" : "");
  $("me-info").textContent = !me.actif ? "" : SOCLE.meteoErreur && !w ? SOCLE.meteoErreur + "." : w ? "Lue par ce téléphone à " + heureTxt(Math.round(w.a / 1000)) + "." : "";
}
async function chercherVille(q) {
  if (SOCLE.demo) return [{name: "Meschers-sur-Gironde", admin1: "Nouvelle-Aquitaine", country: "France", latitude: 45.5583, longitude: -0.9542}];
  const r = await fetch("https://geocoding-api.open-meteo.com/v1/search?count=5&format=json&language=fr&name=" + encodeURIComponent(q));
  const d = await r.json(); return (d && d.results) || [];
}
$("me-cherche").onclick = async () => {
  const q = $("me-ville").value.trim(); if (!q) { toast("Saisissez une ville"); return; }
  let res; try { res = await chercherVille(q); } catch (e) { toast("Recherche impossible (ce téléphone a-t-il internet ?)"); return; }
  if (!res.length) { toast("Ville « " + q + " » introuvable"); return; }
  $("me-choix").innerHTML = res.map((g, i) => '<a data-i="' + i + '"><span class="lt">' + esc(g.name) + '</span><span class="lv">' + esc([g.admin1, g.country].filter(Boolean).join(", ")) + '</span></a>').join("");
  $("me-choix").querySelectorAll("a").forEach(a => a.onclick = () => {
    const g = res[+a.dataset.i];
    SOCLE.meChoix = {ville: [g.name, g.admin1, g.country].filter(Boolean).join(", "), lat: (Math.round(g.latitude * 1000) / 1000).toString(), lon: (Math.round(g.longitude * 1000) / 1000).toString()};
    $("me-choix").innerHTML = ""; $("me-lieu").textContent = "Lieu : " + SOCLE.meChoix.ville; $("me-actif").checked = true;
  });
};
$("me-ville").onkeydown = e => { if (e.key === "Enter") $("me-cherche").click(); };
$("me-ok").onclick = async () => {
  const c = SOCLE.meChoix;
  if ($("me-actif").checked && !c) { toast("Choisissez d'abord une ville"); return; }
  if (await post("/api/meteo", {actif: $("me-actif").checked ? 1 : 0, ville: c ? c.ville : "", lat: c ? c.lat : "", lon: c ? c.lon : ""}, "Enregistré"))
    setTimeout(() => { chargerMeteo(); chargerModule(); }, 4000);
};

// ---------- sauvegarde des paramètres
$("sv-imp").onchange = async e => {
  const f = e.target.files[0]; e.target.value = ""; if (!f) return;
  const t = await f.text();
  if (!t.startsWith("# socle-reglages ")) { toast("Ce fichier n'est pas une sauvegarde de paramètres"); return; }
  if (!confirm("Remplacer les paramètres du module par ceux de ce fichier ? Le module redémarre ensuite.")) return;
  try {
    const r = await api("/api/reglages/import", {method: "POST", headers: {"Content-Type": "text/plain"}, body: t});
    if (r.ok === false) { toast(r.error || "refusé"); return; }
    toast(r.n + " réglages restaurés : le module redémarre…"); setTimeout(() => location.reload(), 15000);
  } catch (err) { toast("Envoi impossible"); }
};

// ---------- sécurité
$("se-ok").onclick = async () => {
  const a = $("se-1").value, b = $("se-2").value;
  if (a.length < 8) { toast("8 caractères au minimum"); return; }
  if (a !== b) { toast("Les deux mots de passe diffèrent"); return; }
  if (await post("/api/securite", {mdp: a}, "Enregistré : les autres appareils devront se reconnecter")) { $("se-1").value = $("se-2").value = ""; chargerModule(); }
};
$("se-moi").onclick = async () => { if (await post("/api/deconnexion", null, "Ce téléphone est déconnecté")) { SOCLE.connecte = false; if (SOCLE._d) SOCLE._d.cx = false; chargerModule(); } };
$("se-tous").onclick = async () => { if (confirm("Déconnecter tous les appareils, celui-ci compris ? Chacun devra retaper le mot de passe.") && await post("/api/deconnexion/tous", null, "Tous les appareils sont déconnectés")) { SOCLE.connecte = false; if (SOCLE._d) SOCLE._d.cx = false; chargerModule(); } };

// ---------- lecture incrémentale commune (journal, Espion, futurs modules)
// Le module garde un petit tampon numéroté (n croissant). La page ne demande que ce qui suit le dernier numéro
// reçu (`depuis`) et garde tout tant qu'elle reste ouverte : la liste n'a pas de limite, « Effacer » la vide.
// Signale les lignes que le module a déjà écrasées (téléphone en veille) et une numérotation qui recommence
// (redémarrage, journal effacé).
//   url(depuis) -> adresse ; extraire(réponse) -> {lignes, dernier} (dernier : plus grand numéro du module, si connu)
//   parReponse : nombre maximal de lignes par réponse (relance aussitôt tant qu'elle est pleine)
//   garder : false si l'appareil range lui-même les lignes ; auAjout(nouvelles, evenements), auTrou(n), auRecommence()
class FluxModule {
  constructor(o) { this.o = o; this.lignes = []; this.dernier = 0; this.enCours = false; this.minuterie = null; }
  async lire() {
    if (this.enCours) return;
    this.enCours = true;
    try {
      for (let k = 0; k < 10; k++) {
        const r = this.o.extraire(await api(this.o.url(this.dernier)));
        let L = r.lignes || [];
        const recommence = (r.dernier != null && r.dernier < this.dernier) || (L.length && L[0].n <= this.dernier && L[L.length - 1].n < this.dernier);
        if (recommence) {
          this.dernier = 0;
          if (this.o.garder !== false) this.lignes.push({recommence: true, t: Date.now()});
          if (this.o.auRecommence) this.o.auRecommence();
          if (r.dernier != null) continue;  // relire depuis le début
        }
        L = L.filter(l => l.n > this.dernier);
        if (!L.length) break;
        const ev = [];
        if (this.dernier && L[0].n > this.dernier + 1) {
          const perdues = L[0].n - this.dernier - 1;
          ev.push({trou: perdues, avant: L[0].n});
          if (this.o.garder !== false) this.lignes.push({trou: perdues, t: Date.now()});
          if (this.o.auTrou) this.o.auTrou(perdues);
        }
        this.dernier = L[L.length - 1].n;
        if (this.o.garder !== false) for (const l of L) this.lignes.push(l);
        if (this.o.auAjout) this.o.auAjout(L, ev);
        if (!this.o.parReponse || L.length < this.o.parReponse) break;
      }
    } catch (e) {} finally { this.enCours = false; }
  }
  demarrer(periodeMs) {
    if (this.minuterie) return;
    this.lire();
    this.minuterie = setInterval(() => { if (!document.hidden) this.lire(); }, periodeMs || 3000);
  }
  arreter() { clearInterval(this.minuterie); this.minuterie = null; }
  effacer() { this.lignes = []; }
}
SOCLE.FluxModule = FluxModule;

// ---------- journal : 10 lignes dans État du module, visionneuse complète dans Plus › Journal
function ligneJournal(l) { return '<div class="jl ' + l.t + '"><b>' + l.t + "</b> " + (l.e ? heureTxt(l.e) : "n°" + l.d + " +" + dureeTxt(l.ms / 1000)) + " · " + esc(l.x) + "</div>"; }
async function chargerJournalMini() {
  let L; try { L = await api("/api/journal?n=10"); } catch (e) { return; }
  $("mo-journal").innerHTML = L.length ? L.slice().reverse().map(ligneJournal).join("") : '<p class="small" style="margin:0">Aucune ligne.</p>';
}
const JV = {filtre: "tout", pause: false, depuis: Date.now()};
const JOURNAL = new FluxModule({url: d => "/api/journal?depuis=" + d, extraire: r => ({lignes: r}), auAjout: () => afficherJournal(false)});
function journalVisible(l) { return l.trou || l.recommence || JV.filtre === "tout" || (JV.filtre === "E" ? l.t === "E" : l.t === "E" || l.t === "W"); }
// Plus récentes en haut ; séparateur à chaque nouveau démarrage du module.
function htmlJournal(L) {
  let h = "";
  for (let i = L.length - 1; i >= 0; i--) {
    const l = L[i];
    if (!journalVisible(l)) continue;
    if (l.trou) { h += '<div class="jsep">… ' + l.trou + " ligne" + (l.trou > 1 ? "s" : "") + " perdue" + (l.trou > 1 ? "s" : "") + " (déjà écrasées par le module)</div>"; continue; }
    if (l.recommence) { h += '<div class="jsep">Numérotation du journal recommencée</div>'; continue; }
    h += ligneJournal(l);
    const p = L[i - 1];
    if (p && p.d != null && l.d != null && p.d !== l.d && !p.trou && !p.recommence) h += '<div class="jsep">Démarrage n°' + l.d + "</div>";
  }
  return h;
}
function afficherJournal(tout) {
  const n = JOURNAL.lignes.filter(l => l.n).length;
  $("j-compte").textContent = n + " ligne" + (n > 1 ? "s" : "") + (JV.pause ? " · en pause" : "");
  if (JV.pause && !tout) return;
  const h = htmlJournal(JOURNAL.lignes);
  $("j-lignes").innerHTML = h || '<p class="small" style="margin:0">' + (n ? "Aucune ligne pour ce filtre." : "Vide.") + "</p>";
}
$("j-filtre").onclick = e => { const b = e.target.closest("button"); if (!b) return; JV.filtre = b.dataset.f; document.querySelectorAll("#j-filtre button").forEach(x => x.classList.toggle("sel", x === b)); afficherJournal(true); };
$("j-pause").onclick = () => { JV.pause = !JV.pause; $("j-pause").textContent = JV.pause ? "Reprendre" : "Pause"; afficherJournal(true); };
$("j-effacer").onclick = () => { if (confirm("Effacer les lignes affichées ? Le module garde les siennes ; pensez à exporter avant.")) { JOURNAL.effacer(); afficherJournal(true); } };
function journalTexte() {
  return JOURNAL.lignes.filter(journalVisible).map(l => l.trou ? "… " + l.trou + " ligne(s) perdue(s)" : l.recommence ? "--- numérotation recommencée ---" : (l.e ? new Date(l.e * 1000).toLocaleString("fr-FR") : "démarrage " + l.d + " +" + Math.round(l.ms / 1000) + " s") + " [" + l.t + "] " + l.x).join("\n") + "\n";
}
async function chargerJournal() { afficherJournal(true); JOURNAL.demarrer(3000); }
$("j-ok").onclick = async () => { const x = $("j-note").value.trim(); if (!x) return; if (await post("/api/journal/note", {x}, "Noté")) { $("j-note").value = ""; JOURNAL.lire(); } };
// Copie : l'API du presse-papiers n'existe qu'en HTTPS ; le module est en HTTP, d'où la copie par sélection.
function copierTexte(t) {
  if (navigator.clipboard && window.isSecureContext) return navigator.clipboard.writeText(t);
  const a = document.createElement("textarea");
  a.value = t; a.setAttribute("readonly", ""); a.style.cssText = "position:fixed;top:0;left:0;opacity:0;font-size:16px";
  document.body.appendChild(a); a.focus(); a.select(); a.setSelectionRange(0, t.length);
  const ok = document.execCommand("copy"); a.remove();
  return ok ? Promise.resolve() : Promise.reject(new Error("copie"));
}
SOCLE.copierTexte = copierTexte;
$("j-copier").onclick = async () => { try { await copierTexte(journalTexte()); toast("Journal copié"); } catch (e) { toast("Copie impossible : utilisez Exporter"); } };
// État du module en tête du fichier : en mode production, le journal ne garde plus ces mesures.
$("j-export").onclick = () => {
  const m = SOCLE.module, a = document.createElement("a"), ko = o => Math.round(o / 1024) + " Ko";
  const w = m && m.wifi || {}, q = m && m.mqtt || {};
  const ha = !q.actif ? "désactivé" : (q.connecte ? "connecté" : "non connecté") + (q.echange == null ? "" : ", dernier échange à " + new Date(Date.now() - q.echange * 1000).toLocaleTimeString("fr-FR"));
  const tete = m ? "Relevé le " + new Date().toLocaleString("fr-FR") + "\nVersion " + m.version + (SOCLE.enProduction ? ", mode production" : "") + ", en marche depuis " + dureeTxt(m.uptime) + ", mémoire " + ko(m.tas) + " (minimum " + ko(m.tas_min) + "), plus grand bloc " + ko(m.bloc) + "\nWi-Fi " + (w.ssid ? w.ssid + ", " + w.rssi + " dBm (" + w.qualite + ")" : "non connecté") + "\nHome Assistant " + ha + "\n\n" : "";
  a.href = URL.createObjectURL(new Blob([tete + journalTexte()], {type: "text/plain"}));
  a.download = "journal-" + (m ? m.nom : "module") + ".txt"; a.click();
};

// ---------- démo (?demo) : un module fictif, pour voir l'application sans module
function demoApi(chemin, opt) {
  const [p, qs] = chemin.split("?"), q = new URLSearchParams(qs || "");
  const D = SOCLE._d || (SOCLE._d = {mq: {actif: true, connecte: true, hote: "mqtt.maison.fr", port: 8883, util: "module", aMdp: true, tls: true, prefixe: "homeassistant", sujet: "demo", erreur: ""}, auth: /[?&]verrou\b/.test(location.search), me: {actif: true, ville: "Meschers-sur-Gironde, Nouvelle-Aquitaine, France", lat: "45.558", lon: "-0.954"}});
  const now = Math.round(Date.now() / 1000);
  if (SOCLE.demoAppareil) { const r = SOCLE.demoAppareil(p, q, opt); if (r) return Promise.resolve(r); }
  const R = {
    "/api/module": {nom: "demo", titre: "Démonstration", version: "1.0.0", variante: "complet", point_acces: "Demo-Setup", uptime: 108000, raison: "mise à jour", demarrages: 14, tas: 168000, tas_min: 121000, tas_total: 290000, bloc: 98000, auth: D.auth, connecte: !D.auth || !!D.cx, sessions: D.auth ? 3 : 0, wifi: {ssid: "Livebox-Maison", rssi: -63}, mqtt: {actif: D.mq.actif, connecte: D.mq.connecte}, maj: {derniere: "1.1.0"}, meteo: D.me},
    "/api/meteo": D.me,
    "/api/maj": {version: "1.0.0", variante: "complet", depot: "fquillerier/esp32-socle", min: "0.1.0", etat: "", progression: -1, derniere: "1.1.0", verifieA: now - 3600, erreur: ""},
    "/api/wifi": {ssid: D.ssid || "Livebox-Maison", rssi: -63, qualite: "bon", bssid: "A4:3E:51:00:11:7C", canal: 6, ip: "192.168.1.43", mac: "D4:8A:FC:4F:B7:D8", nom: "demo.local", recherche: false, rechercheA: now - 12, travail: 0, dernier: "", dernierOk: true, dernierA: 0,
      reseaux: [{ssid: "Livebox-Maison", rssi: -63, ouvert: false}, {ssid: "Livebox-Maison-Ext", rssi: -66, ouvert: false}, {ssid: "FreeWifi_secure", rssi: -74, ouvert: false}, {ssid: "Voisin-5G", rssi: -83, ouvert: false}]},
    "/api/mqtt": D.mq,
    "/api/journal": [{n: 1, t: "S", e: now - 108000, ms: 120, d: 14, x: "Démarrage n°14, cause : mise à jour"}, {n: 2, t: "S", e: now - 107990, ms: 4100, d: 14, x: "Wi-Fi connecté à « Livebox-Maison », -63 dBm (bon)"}, {n: 3, t: "E", e: now - 5400, ms: 0, d: 14, x: "MQTT : serveur injoignable"}],
  };
  if (opt && opt.method === "POST") {
    if (p === "/api/wifi/connect") D.ssid = q.get("ssid");
    if (p === "/api/securite") { D.auth = true; D.cx = true; }
    if (p === "/api/meteo") Object.assign(D.me, {actif: q.get("actif") === "1", ville: q.get("ville"), lat: q.get("lat"), lon: q.get("lon")});
    return Promise.resolve({ok: true});
  }
  return Promise.resolve(R[p] || {});
}

// ---------- confirmations dans la page (0.23.2) : remplace la boîte OK du navigateur, pour le socle comme pour
// l'appareil. confirm(texte) ouvre la boîte et répond false ; « Confirmer » rejoue le même appui (clic ou choix de
// fichier), et confirm répond alors true.
const CF = {el: null, ev: "click", ok: null};
document.addEventListener("click", e => { if (!e.target.closest("#cf-ov")) { CF.el = e.target; CF.ev = "click"; } }, true);
document.addEventListener("change", e => { CF.el = e.target; CF.ev = "change"; }, true);
// SOCLE.demander(texte, oui) : la même boîte, qui appelle oui() sur « Confirmer ».
SOCLE.demander = (msg, oui) => {
  $("cf-txt").textContent = msg; ouvrirFenetre($("cf-ov"), $("cf-non"));
  $("cf-non").onclick = () => fermerFenetre($("cf-ov"));
  $("cf-form").onsubmit = e => { e.preventDefault(); fermerFenetre($("cf-ov")); oui(); };
};
window.confirm = function (msg) {
  if (CF.ok === msg) { CF.ok = null; return true; }
  const el = CF.el, ev = CF.ev;
  SOCLE.demander(msg, () => { if (!el) return; CF.ok = msg;
    if (ev === "click") el.click(); else el.dispatchEvent(new Event("change", {bubbles: true})); CF.ok = null; });
  return false;
};
document.addEventListener("keydown", e => {
  if (e.key !== "Escape") return;
  if ($("cx-ov").classList.contains("v")) fermerConnexion();
  else if ($("cf-ov").classList.contains("v")) $("cf-non").click();
});

// ---------- calendrier du mois (0.28.0) : en français, lundi en premier, quelle que soit la langue du navigateur.
// SOCLE.calendrier(el, max) remplit el, d'aujourd'hui à max jours. el.value lit ou choisit le jour ("2026-12-24") et
// affiche son mois ; un appui sur un jour envoie « change », comme une liste.
SOCLE.jour = d => d.getFullYear() + "-" + pad(d.getMonth() + 1) + "-" + pad(d.getDate());
SOCLE.calendrier = (el, max) => {
  let choisi = "", an, mois;
  const dans = k => { const d = new Date(); d.setHours(12, 0, 0, 0); d.setDate(d.getDate() + k); return SOCLE.jour(d); };
  const dessiner = () => {
    const min = dans(0), fin = dans(max), n = new Date(an, mois + 1, 0).getDate(), v = k => SOCLE.jour(new Date(an, mois, k, 12));
    const fl = (s, nom, off) => '<button type="button" data-mois="' + s + '" aria-label="' + nom + '"' + (off ? " disabled" : "") + ">" + (s < 0 ? "‹" : "›") + "</button>";
    let h = '<div class="calh">' + fl(-1, "Mois précédent", v(1) <= min) + '<b aria-live="polite">' +
      new Date(an, mois, 1).toLocaleDateString("fr-FR", {month: "long", year: "numeric"}) + "</b>" + fl(1, "Mois suivant", v(n) >= fin) + '</div><div class="calg">' +
      ["lu", "ma", "me", "je", "ve", "sa", "di"].map(x => '<span aria-hidden="true">' + x + "</span>").join("") + "<i></i>".repeat((new Date(an, mois, 1).getDay() + 6) % 7);
    for (let k = 1; k <= n; k++) {
      const j = v(k), sel = j === choisi;
      h += '<button type="button" data-jour="' + j + '"' + (j < min || j > fin ? " disabled" : "") + ' class="' + (sel ? "sel" : "") + (j === min ? " auj" : "") + '" aria-pressed="' + sel +
        '" aria-label="' + new Date(an, mois, k, 12).toLocaleDateString("fr-FR", {weekday: "long", day: "numeric", month: "long"}) + '">' + k + "</button>";
    }
    el.innerHTML = h + "</div>";
  };
  Object.defineProperty(el, "value", {configurable: true, get: () => choisi, set: v => {
    choisi = v || ""; const p = (choisi || dans(0)).split("-"); an = +p[0]; mois = p[1] - 1; dessiner();
  }});
  el.classList.add("cal"); el.setAttribute("role", "group");
  el.onclick = e => {
    const b = e.target.closest("button"); if (!b) return;
    if (b.dataset.mois) {
      const d = new Date(an, mois + +b.dataset.mois, 1); an = d.getFullYear(); mois = d.getMonth(); dessiner();
      (el.querySelector('[data-mois="' + b.dataset.mois + '"]:not(:disabled)') || el.querySelector("[data-mois]:not(:disabled)")).focus();
    } else { el.value = b.dataset.jour; el.querySelector(".sel").focus(); el.dispatchEvent(new Event("change", {bubbles: true})); }
  };
  el.value = "";
};

// ---------- clavier et lecteurs d'écran
// Les liens sans adresse et les tuiles s'atteignent avec Tab et s'activent avec Entrée ou Espace ; les boutons de
// choix disent lequel est choisi. L'appareil complète ces sélecteurs avant l'ajout de ses éléments.
SOCLE.cliquables = "a:not([href]),[data-go]:not(button),[data-room],[data-ssid]";
SOCLE.choix = ".seg button,.slot";
function rendreAccessible(e) {
  if (e.matches(SOCLE.cliquables) && !e.hasAttribute("tabindex")) {
    e.tabIndex = 0;
    if (!e.hasAttribute("role")) e.setAttribute("role", e.matches("[data-go],[data-tab],[data-room]") ? "link" : "button");
  }
  if (e.matches(SOCLE.choix)) e.setAttribute("aria-pressed", e.classList.contains("sel") || e.classList.contains("on"));
}
SOCLE.accessible = racine => { rendreAccessible(racine); racine.querySelectorAll(SOCLE.cliquables + "," + SOCLE.choix).forEach(rendreAccessible); };
SOCLE.accessible(document.body);
new MutationObserver(L => L.forEach(m => {
  if (m.type === "attributes") rendreAccessible(m.target);
  else m.addedNodes.forEach(n => { if (n.nodeType === 1) SOCLE.accessible(n); });
})).observe(document.body, {childList: true, subtree: true, attributes: true, attributeFilter: ["class"]});
document.addEventListener("keydown", e => {
  if ((e.key !== "Enter" && e.key !== " ") || e.repeat || !e.target.matches(SOCLE.cliquables)) return;
  e.preventDefault(); e.target.click();
  // La vue a changé et l'élément n'est plus visible : le focus passe au retour de la nouvelle vue, sinon à l'onglet.
  if (!e.target.getClientRects().length && document.activeElement === e.target || document.activeElement === document.body) {
    const c = document.querySelector(".view.on .back") || document.querySelector(".tabs a.act"); if (c) c.focus();
  }
});

// ---------- démarrage
window.addEventListener("pageshow", e => { if (e.persisted) location.reload(); });  // retour arrière : page en mémoire
appliquerTheme();
$("pr-page").hidden = true;
try { if (localStorage.getItem("production")) reglerProduction(true); } catch (e) {}  // pas d'accueil vide en attendant
chargerModule().then(() => SOCLE.vue === "prod" && chargerProduction());
setInterval(() => { chargerModule(); if (SOCLE.vue === "module") chargerJournalMini(); }, 10000);
