#include "ha.h"

#include <algorithm>

#include "json.h"
#include "maj.h"
#include "mqtt.h"
#include "noyau.h"
#include "socle.h"

namespace socle {

static void publierProduction() {
    mqtt().publier(mqtt().sujet("production"), noyau().productionReglee() ? "ON" : "OFF", true);
}

void HaModule::abonner() {
    Mqtt& m = mqtt();
    // Le module ne vérifie pas seul les versions : redémarrage, puis lecture de la dernière version publiée et
    // installation si elle est plus récente.
    m.abonner(m.sujet("maj/installer"),
              [](const std::string&, const std::string&) { maj().installerDerniere("Home Assistant"); });
    if (!noyau().identite().modeProduction) return;
    m.abonner(m.sujet("production/set"), [](const std::string&, const std::string& message) {
        activerProduction(message == "ON", "Home Assistant");
        // Avant le redémarrage, pour que l'interrupteur ne revienne pas en arrière dans Home Assistant.
        publierProduction();
    });
}

std::string HaModule::debut(const char* composant, const char* cle, const char* nom) const {
    std::string id = std::string(prefixe_) + cle;
    std::string j =
        "{\"name\":" + jsonTexte(nom) + ",\"uniq_id\":" + jsonTexte(std::string(noyau().identite().nom) + "_" + id);
    if (*prefixe_) j += ",\"default_entity_id\":" + jsonTexte(std::string(composant) + "." + id);
    return j;
}

void HaModule::decouverte(const std::string& dev) {
    Mqtt& m = mqtt();
    const std::string p = prefixe_, dispo = ",\"avty_t\":" + jsonTexte(m.sujetDisponibilite()),
                      fin = ",\"dev\":" + dev + "}";
    // Sans sujet de disponibilité : lisible module déconnecté.
    const std::string alerte = jsonTexte(m.sujet("alerte"));
    m.decouverte("sensor", p + "alerte",
                 debut("sensor", "alerte", "Dernière alerte") + ",\"stat_t\":" + alerte +
                     ",\"val_tpl\":\"{{ value_json.texte }}\",\"json_attr_t\":" + alerte +
                     ",\"ic\":\"mdi:alert-circle-outline\"" + fin);
    m.decouverte("update", p + "firmware",
                 debut("update", "firmware", "Firmware") + ",\"stat_t\":" + jsonTexte(m.sujet("maj")) +
                     ",\"cmd_t\":" + jsonTexte(m.sujet("maj/installer")) +
                     ",\"pl_inst\":\"install\",\"dev_cla\":\"firmware\",\"ent_cat\":\"config\"" + dispo + fin);
    if (!noyau().identite().modeProduction) return;
    const std::string prod = m.sujet("production");
    m.decouverte("switch", p + "production",
                 debut("switch", "production", "Mode production") + ",\"stat_t\":" + jsonTexte(prod) + ",\"cmd_t\":" +
                     jsonTexte(prod + "/set") + ",\"ent_cat\":\"config\",\"ic\":\"mdi:memory\"" + dispo + fin);
}

void HaModule::etats(const char* titre) {
    const Identite& id = noyau().identite();
    if (id.modeProduction) publierProduction();
    std::string derniere = jsonLireTexte(maj().jsonEtat(), nullptr, "derniere");
    mqtt().publier(mqtt().sujet("maj"),
                   "{\"installed_version\":" + jsonTexte(id.version) +
                       ",\"latest_version\":" + (derniere.empty() ? jsonTexte(id.version) : jsonTexte(derniere)) +
                       ",\"title\":" + jsonTexte(titre) + ",\"release_url\":" +
                       jsonTexte(std::string("https://github.com/") + id.depot + "/releases") + "}",
                   true);
}

void HaModule::alertes() {
    Noyau& n = noyau();
    std::string message;
    n.verrouJournal(true);
    const Journal& j = n.journalBrut();
    // La numérotation continue d'un démarrage à l'autre.
    if (j.dernier() > JOURNAL_LIGNES) lue_ = std::max<uint32_t>(lue_, j.dernier() - JOURNAL_LIGNES);
    while (lue_ < j.dernier() && message.empty()) {
        const LigneJournal* l = j.ligne(++lue_);
        if (!l || l->demarrage != n.numeroDemarrage()) continue;
        if (l->type != 'E' && !(avertissements_ && l->type == 'W')) continue;
        if (ignorer_ && ignorer_(l->texte)) continue;
        message = "{\"texte\":" + jsonTexte(l->texte) + ",\"quand\":" + jsonDate(l->epoch) + ",\"niveau\":\"" +
                  (l->type == 'E' ? "erreur" : "avertissement") + "\"}";
    }
    n.verrouJournal(false);
    if (!message.empty() && !mqtt().publier(mqtt().sujet("alerte"), message, true)) lue_--;
}

}  // namespace socle
