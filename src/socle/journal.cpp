#include "journal.h"

#include <stdio.h>
#include <string.h>

#include <vector>

#include "json.h"

namespace socle {

void copieUtf8(char* dst, size_t cap, const char* src) {
    if (!cap) return;
    size_t n = src ? strlen(src) : 0;
    if (n >= cap) {
        n = cap - 1;
        // Recule jusqu'au début d'un caractère : un octet 10xxxxxx est une suite de caractère.
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    if (n) memcpy(dst, src, n);
    dst[n] = 0;
}

void Journal::attacher(MemoireJournal* m, bool production) {
    m_ = m;
    if (!m_) return;
    const size_t voulu = production ? JOURNAL_LIGNES_PRODUCTION : JOURNAL_LIGNES;
    cap_ = m_->magie == JOURNAL_MAGIE_PRODUCTION ? JOURNAL_LIGNES_PRODUCTION : JOURNAL_LIGNES;
    bool ok = m_->magie == JOURNAL_MAGIE || m_->magie == JOURNAL_MAGIE_PRODUCTION;
    // Contrôle de cohérence : la ligne la plus récente doit porter le numéro annoncé.
    if (ok && m_->seq) ok = place(m_->seq).seq == m_->seq;
    if (ok && cap_ == voulu) return;
    std::vector<LigneJournal> reprises(ok ? JOURNAL_LIGNES_PRODUCTION : 0);
    reprises.resize(copier(reprises.data(), reprises.size()));
    cap_ = voulu;
    restaurer(reprises.data(), reprises.size());
}

void Journal::vider() {
    memset(m_, 0, offsetof(MemoireJournal, lignes) + cap_ * sizeof(LigneJournal));
    m_->magie = cap_ == JOURNAL_LIGNES ? JOURNAL_MAGIE : JOURNAL_MAGIE_PRODUCTION;
}

uint32_t Journal::ajouter(char type, const char* texte, uint32_t epoch, uint32_t ms) {
    if (!m_) return 0;
    m_->seq++;
    LigneJournal& l = place(m_->seq);
    l.seq = m_->seq;
    l.ms = ms;
    l.epoch = epoch;
    l.demarrage = demarrage_;
    l.type = type;
    copieUtf8(l.texte, sizeof(l.texte), texte);
    return m_->seq;
}

const LigneJournal* Journal::ligne(uint32_t seq) const {
    if (!m_ || !seq || seq > m_->seq || m_->seq - seq >= cap_) return nullptr;
    const LigneJournal& l = place(seq);
    return l.seq == seq ? &l : nullptr;
}

std::string Journal::json(uint32_t depuis, size_t max) const {
    std::string j;
    ecrireJson(depuis, max, [&j](const std::string& morceau) { j += morceau; });
    return j;
}

void Journal::ecrireJson(uint32_t depuis, size_t max, const std::function<void(const std::string&)>& sortie,
                         const std::function<void(bool)>& verrou) const {
    sortie("[");
    if (verrou) verrou(true);
    uint32_t dernierSeq = m_ ? m_->seq : 0;
    if (verrou) verrou(false);
    // Numéro inconnu du module (journal effacé, autre module) : tout ce qu'il garde, la page voit que la
    // numérotation a recommencé.
    if (depuis > dernierSeq) depuis = 0;
    if (m_ && dernierSeq > depuis) {
        uint32_t premier = dernierSeq - depuis > max ? dernierSeq - (uint32_t)max + 1 : depuis + 1;
        bool sep = false;
        for (uint32_t s = premier; s <= dernierSeq; s++) {
            // Copie de la ligne sous le verrou, puis mise en forme et envoi sans le verrou : une autre tâche qui
            // écrit au journal n'attend jamais le réseau.
            LigneJournal l;
            if (verrou) verrou(true);
            const LigneJournal* p = ligne(s);
            if (p) l = *p;
            if (verrou) verrou(false);
            if (!p) continue;
            char tete[96];
            snprintf(tete, sizeof(tete),
                     "{\"n\":%lu,\"t\":\"%c\",\"e\":%lu,\"ms\":%lu,\"d\":%u,\"x\":", (unsigned long)l.seq,
                     l.type > ' ' && l.type != '"' && l.type != '\\' ? l.type : '?', (unsigned long)l.epoch,
                     (unsigned long)l.ms, (unsigned)l.demarrage);
            std::string j = sep ? "," : "";
            j += tete;
            j += jsonTexte(l.texte);
            j += "}";
            sortie(j);
            sep = true;
        }
    }
    sortie("]");
}

size_t Journal::copier(LigneJournal* sortie, size_t n) const {
    if (!m_ || !m_->seq) return 0;
    size_t k = 0;
    uint32_t premier = m_->seq >= n ? m_->seq - (uint32_t)n + 1 : 1;
    for (uint32_t s = premier; s <= m_->seq && k < n; s++) {
        const LigneJournal* l = ligne(s);
        if (l) sortie[k++] = *l;
    }
    return k;
}

void Journal::restaurer(const LigneJournal* lignes, size_t n) {
    if (!m_) return;
    vider();
    for (size_t i = 0; i < n; i++) {
        if (!lignes[i].seq || lignes[i].seq <= m_->seq) continue;  // dans l'ordre, sans doublon
        m_->seq = lignes[i].seq;
        place(m_->seq) = lignes[i];
    }
}

}  // namespace socle
