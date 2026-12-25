// ---------- Historique lu dans Home Assistant, commun aux cartes des modules. Placé par outils/carte_ha.py de chaque
// module dans sa carte. lire(message) : la requête WebSocket de Home Assistant (hass.callWS).
class HistoriqueHa {
  constructor(lire) { this.lire = lire; this.jours = new Map(); }

  // États enregistrés entre deux instants (secondes) : pour chaque entité, une fonction qui donne son état à un instant.
  // Les instants sont demandés dans l'ordre. null : pas encore d'état, inconnu ou module déconnecté.
  async etats(ids, debut, fin, attributs) {
    const r = await this.lire({
      type: "history/history_during_period", start_time: new Date(debut * 1000).toISOString(), end_time: new Date(fin * 1000).toISOString(),
      entity_ids: ids, minimal_response: !attributs, no_attributes: !attributs, significant_changes_only: false,
    });
    return new Map(ids.map(id => {
      const l = r[id] || [];
      let i = -1;
      return [id, t => {
        while (i + 1 < l.length && (l[i + 1].lu || l[i + 1].lc) <= t) i++;
        return i < 0 || l[i].s === "unavailable" || l[i].s === "unknown" ? null : l[i];
      }];
    }));
  }

  // Augmentation d'un compteur entre deux instants (secondes). 0 sans relevé.
  async hausse(id, debut, fin, units) {
    const r = await this.lire({
      type: "recorder/statistic_during_period", statistic_id: id, types: ["change"], units,
      fixed_period: {start_time: new Date(debut * 1000).toISOString(), end_time: new Date(fin * 1000).toISOString()},
    });
    return r.change || 0;
  }

  // Statistiques par jour depuis le premier relevé, que Home Assistant ne supprime jamais. Gardées 10 min, sauf erreur.
  parJour(ids, types, units) {
    const cle = ids.join(), connu = this.jours.get(cle);
    if (connu && Date.now() - connu.lu < 600000) return connu.promesse;
    const promesse = this.lire({
      type: "recorder/statistics_during_period", start_time: new Date(0).toISOString(), statistic_ids: ids, period: "day", types, units,
    });
    this.jours.set(cle, {lu: Date.now(), promesse});
    promesse.catch(() => this.jours.delete(cle));
    return promesse;
  }
}
