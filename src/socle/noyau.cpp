#include "noyau.h"

#include <esp_heap_caps_init.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <stdarg.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "automate.h"

namespace socle {

// Le journal vit dans une mémoire que le redémarrage n'efface pas (crash, chien de garde, mise à jour). Le tampon des
// réponses web est rangé juste derrière : en mode production, la fin du journal et le début de ce tampon ne servent
// plus, et sont rendus d'un seul tenant à la mémoire libre (environ 14 Ko).
static const size_t TAMPON_WEB = 6144, TAMPON_WEB_PRODUCTION = 1024;
struct MemoireFixe {
    MemoireJournal journal;
    char web[TAMPON_WEB];
};
__NOINIT_ATTR static MemoireFixe g_fixe;
// Raison d'un redémarrage demandé, lue au démarrage suivant : une seule ligne au journal (« Démarrage n°63, cause :
// mise à jour vers 2.0.0 ») au lieu de « Redémarrage : … » puis « cause : redémarrage demandé ».
struct RaisonRedemarrage {
    uint32_t magie;
    char texte[64];
};
__NOINIT_ATTR static RaisonRedemarrage g_raison;
static const uint32_t MAGIE_RAISON = 0x52414953UL;
static char g_raisonLue[64];

static const uint32_t HEURE_VALIDE = 1700000000UL;  // avant : heure pas encore reçue d'Internet
static const uint32_t HEURE_MAX = 2100000000UL;     // après (2036) : heure fausse, comme si elle n'était pas reçue
static const uint32_t CHIEN_DE_GARDE_S = 30;
static const uint32_t CHIEN_DE_GARDE_DEMARRAGE_S = 180;    // pendant setup(), avant le premier tour de boucle
static const uint32_t JOURNAL_FLASH_MS = 600000UL;         // copie en flash toutes les 10 min si changement
static const uint32_t JOURNAL_FLASH_ERREUR_MS = 300000UL;  // 5 min après une erreur
static const size_t JOURNAL_FLASH_LIGNES = 3900 / sizeof(LigneJournal);  // une entrée NVS : moins de 4000 octets

static Noyau g_noyau;
Noyau& noyau() { return g_noyau; }

Automate& automate() {
    static Automate a([]() -> uint32_t { return millis(); });
    return a;
}

char* Noyau::tamponWeb(size_t& taille) {
    taille = production_ ? TAMPON_WEB_PRODUCTION : TAMPON_WEB;
    return g_fixe.web + TAMPON_WEB - taille;
}

static bool plantage(esp_reset_reason_t r) {
    return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
}

// Mode production : lu une fois, au démarrage. Il cède la place au mode installation, et un plantage y met fin (sauf
// celui d'une installation : la version en place n'est pas en cause).
bool Noyau::lireProduction(esp_reset_reason_t r) {
    productionReglee_ = id_.modeProduction && socle_.getBool("production", false) && socle_.getBool("mq_actif", false);
    if (!productionReglee_) return false;
    if (plantage(r) && !socle_.getString("maj_echec", "").length()) {
        reglerProduction(false);
        return true;
    }
    production_ = !socle_.getString("maj_apres", "").length();
    return false;
}

void Noyau::reglerProduction(bool actif) {
    productionReglee_ = actif;
    socle_.putBool("production", actif);
}

void Noyau::rendreMemoire() {
    intptr_t debut = (intptr_t)&g_fixe.journal.lignes[JOURNAL_LIGNES_PRODUCTION];
    size_t garde;
    intptr_t fin = (intptr_t)tamponWeb(garde);
    if (heap_caps_add_region(debut, fin) != ESP_OK) journal('E', "Mode production : mémoire fixe non rendue");
}

static const char* texteRaison(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_POWERON:
            return "mise sous tension";
        case ESP_RST_SW:
            return "redémarrage demandé";
        case ESP_RST_PANIC:
            return "plantage";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
            return "chien de garde";
        case ESP_RST_BROWNOUT:
            return "baisse de tension";
        case ESP_RST_DEEPSLEEP:
            return "réveil";
        default:
            return "autre";
    }
}

// Le journal peut être écrit depuis d'autres tâches (mise à jour, MQTT) : un verrou le protège. Créé au tout début
// du démarrage, avant toute autre tâche (créé au premier appel, deux tâches pouvaient en créer chacune un).
static SemaphoreHandle_t g_verrouJournal = nullptr;

void Noyau::verrouJournal(bool prendre) {
    if (!g_verrouJournal) return;
    if (prendre)
        xSemaphoreTake(g_verrouJournal, portMAX_DELAY);
    else
        xSemaphoreGive(g_verrouJournal);
}

void Noyau::demarrer(const Identite& id) {
    conserverTrace();
    if (!g_verrouJournal) g_verrouJournal = xSemaphoreCreateMutex();
    id_ = id;
    Serial.begin(115200);
    socle_.begin("socle", false);
    app_.begin("app", false);
    demarrage_ = socle_.getUShort("demarrages", 0) + 1;
    socle_.remove("econome");  // mode « Optimisé pour Home Assistant », retiré en 0.22
    socle_.putUShort("demarrages", demarrage_);
    esp_reset_reason_t r = esp_reset_reason();
    raison_ = texteRaison(r);
    if (r == ESP_RST_SW && g_raison.magie == MAGIE_RAISON) {
        g_raison.texte[sizeof(g_raison.texte) - 1] = 0;
        strlcpy(g_raisonLue, g_raison.texte, sizeof(g_raisonLue));
        raison_ = g_raisonLue;
    }
    g_raison.magie = 0;

    const bool abandon = lireProduction(r);
    journal_.attacher(&g_fixe.journal, production_);
    if (production_) rendreMemoire();
    // Après une coupure de courant la mémoire est perdue : on repart de la copie en flash.
    if (r == ESP_RST_POWERON || r == ESP_RST_BROWNOUT || journal_.dernier() == 0) restaurerJournal();
    journal_.numeroDemarrage(demarrage_);
    journalSauve_ = journal_.dernier();

    // Nouvelle version : l'heure gardée au redémarrage est effacée, elle revient d'Internet. ESP-IDF en garde une
    // partie en mémoire RTC, à un emplacement qui dépend du programme : le 23/12, le premier démarrage en 0.29.0 (trace
    // RTC agrandie) a donné 2085.
    if (socle_.getString("version", "") != id_.version) {
        struct timeval zero = {0, 0};
        settimeofday(&zero, nullptr);
        socle_.putString("version", id_.version);
    }

    setenv("TZ", SOCLE_FUSEAU, 1);
    tzset();
    configTzTime(SOCLE_FUSEAU, "pool.ntp.org", "time.google.com");

    // Pendant setup(), le délai est large : un démarrage long (migration d'un fichier, première écriture de
    // l'historique) déclenchait le chien de garde à 30 s, en boucle (démarrage n°61 du 17/12 : historique perdu).
    // 0.29.0 : 3 min au lieu d'aucune surveillance, un démarrage figé ne reste plus figé. 30 s dès le premier tour.
    esp_task_wdt_init(CHIEN_DE_GARDE_DEMARRAGE_S, true);
    esp_task_wdt_add(NULL);

    // Toujours gardée : en mode production, le tri des lignes ne commence qu'après elle. Un démarrage que personne n'a
    // demandé y est une alerte.
    journal(production_ && r != ESP_RST_SW ? 'W' : 'S', "Démarrage n°%u, cause : %s, %s %s%s", demarrage_, raison_,
            id_.nom, id_.version, production_ ? ", mode production" : "");
    alertesSeules_ = production_;
    if (abandon) journal('E', "Mode production quitté après un plantage : retour au mode complet");
}

void Noyau::boucle() {
    if (!surveille_) {
        surveille_ = true;
        // Réarmé avant de raccourcir le délai : si setup() a duré plus de 30 s (Wi-Fi introuvable, portail ouvert), le
        // nouveau délai serait déjà dépassé et le module redémarrerait en boucle.
        esp_task_wdt_reset();
        esp_task_wdt_init(CHIEN_DE_GARDE_S, true);
        esp_task_wdt_reset();
        uint32_t duree = millis();
        if (duree > 20000UL) journal('W', "Démarrage long : %lu s avant le premier tour de boucle", duree / 1000);
    }
    uint32_t maintenant = millis();
    for (size_t i = 0; i < ntaches_; i++) {
        Planifiee& p = taches_[i];
        if ((int32_t)(maintenant - p.prochaine) < 0) continue;
        Tache t = p.t;  // copie : la tâche peut en planifier ou en annuler d'autres
        if (p.periode) {
            p.prochaine = maintenant + p.periode;
        } else {
            taches_[i] = taches_[--ntaches_];
            i--;
        }
        if (t) t();
    }
    // Copie du journal en flash : régulière si changement, plus tôt après une erreur.
    if (journal_.dernier() != journalSauve_) {
        // Première copie 1 min après le démarrage (au lieu de 10), pour que les lignes du démarrage (cause,
        // version) survivent à une coupure de courant juste après une mise à jour.
        uint32_t attente = erreurRecente_ ? JOURNAL_FLASH_ERREUR_MS : JOURNAL_FLASH_MS;
        if (journalSauveMs_ == 0) attente = 60000UL;
        if (maintenant - journalSauveMs_ >= attente) sauverJournal();
    }
    if (redemarrageA_ && (int32_t)(maintenant - redemarrageA_) >= 0) {
        for (size_t i = 0; i < navant_; i++)
            if (avant_[i]) avant_[i]();
        sauverJournal();
        Serial.flush();
        esp_restart();
    }
}

void Noyau::vivant() { esp_task_wdt_reset(); }

void Noyau::journal(char type, const char* fmt, ...) {
    char texte[JOURNAL_LONGUEUR + 16];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(texte, sizeof(texte), fmt, ap);
    va_end(ap);
    Serial.printf("[%c] %s\n", type, texte);
    if (alertesSeules_ && type != 'E' && type != 'W') return;
    verrouJournal(true);
    journal_.ajouter(type, texte, epoch(), millis());
    if (type == 'E') erreurRecente_ = true;
    verrouJournal(false);
}

uint32_t Noyau::epoch() const {
    uint32_t t = (uint32_t)time(nullptr);
    return t >= HEURE_VALIDE && t < HEURE_MAX ? t : 0;
}

bool Noyau::heureLocale(uint32_t e, struct tm& sortie) const {
    if (!e) return false;
    time_t t = e;
    return localtime_r(&t, &sortie) != nullptr;
}

int Noyau::chaque(uint32_t ms, Tache t) {
    if (ntaches_ >= MAX_TACHES) {
        journal('E', "trop de tâches planifiées");
        return 0;
    }
    int id = prochainId_++;
    taches_[ntaches_++] = {id, ms ? ms : 1, millis() + ms, t};
    return id;
}

int Noyau::apres(uint32_t ms, Tache t) {
    int id = chaque(ms, t);
    if (id) taches_[ntaches_ - 1].periode = 0;
    return id;
}

void Noyau::annuler(int id) {
    for (size_t i = 0; i < ntaches_; i++)
        if (taches_[i].id == id) {
            taches_[i] = taches_[--ntaches_];
            return;
        }
}

void Noyau::avantRedemarrage(Tache t) {
    if (navant_ < MAX_AVANT) avant_[navant_++] = t;
}

void Noyau::redemarrer(const char* raison, uint32_t delaiMs) {
    // Pas de ligne ici : la raison est notée au démarrage suivant (voir g_raison).
    strlcpy(g_raison.texte, raison ? raison : "", sizeof(g_raison.texte));
    g_raison.magie = MAGIE_RAISON;
    redemarrageA_ = millis() + delaiMs;
    if (!redemarrageA_) redemarrageA_ = 1;
}

static QueueHandle_t g_fond = nullptr;
static void tacheFond(void*) {
    void (*f)() = nullptr;
    for (;;)
        if (xQueueReceive(g_fond, &f, portMAX_DELAY) == pdTRUE && f) f();
}

bool Noyau::enFond(void (*travail)()) {
    if (!g_fond) {
        g_fond = xQueueCreate(4, sizeof(travail));
        if (!g_fond) return false;
        if (xTaskCreatePinnedToCore(tacheFond, "fond", production_ ? 3072 : 6144, nullptr, 1, nullptr, 0) != pdPASS) {
            vQueueDelete(g_fond);
            g_fond = nullptr;
            return false;
        }
    }
    return xQueueSend(g_fond, &travail, 0) == pdTRUE;
}

void Noyau::sauverJournal() {
    static LigneJournal copie[JOURNAL_FLASH_LIGNES];
    verrouJournal(true);
    size_t n = journal_.copier(copie, JOURNAL_FLASH_LIGNES);
    uint32_t dernier = journal_.dernier();
    verrouJournal(false);
    socle_.putBytes("journal", copie, n * sizeof(LigneJournal));
    journalSauve_ = dernier;
    journalSauveMs_ = millis();
    erreurRecente_ = false;
}

void Noyau::restaurerJournal() {
    static LigneJournal copie[JOURNAL_FLASH_LIGNES];
    size_t octets = socle_.getBytes("journal", copie, sizeof(copie));
    journal_.restaurer(copie, octets / sizeof(LigneJournal));
}

}  // namespace socle
