#pragma once
// Mémoire utilisable par les données courantes (malloc, String, tâches), en octets.
//
// ESP.getFreeHeap() et ses voisines comptent en plus la mémoire réservée au code (environ 41 Ko, accessible seulement
// par mots de 32 bits) : un seuil comparé à leurs valeurs se déclenche 41 Ko trop tard, donc parfois jamais.

#include <esp_heap_caps.h>
#include <stdint.h>

namespace socle {

inline uint32_t memoireLibre() { return heap_caps_get_free_size(MALLOC_CAP_DEFAULT); }
inline uint32_t memoireMin() { return heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT); }  // depuis le démarrage
inline uint32_t memoireBloc() { return heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT); }

}  // namespace socle
