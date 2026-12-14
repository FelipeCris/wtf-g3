/* s2_mrc.h - Maximal-Ratio Combining (MRC) para IQ multi-cadena Sparrow2.
 *
 * Contrato de interfaz (coordinador). DSP PURO, host-testable, SIN I/O de
 * dispositivo: combina N cadenas de recepcion (G3 quadversity RXDFE0..3) en un
 * unico flujo IQ, co-fasando y ponderando cada cadena por su SNR estimada.
 *
 * Reemplaza la SELECCION de cadena por COMBINACION (ganancia ~10*log10(N) sobre
 * la mejor cadena en el caso ideal de ruido no correlacionado). Ver TODO(mrc) en
 * s2_sdr_daemon.c / s2_ap_hook.c / s2_diversity.h.
 *
 * Alcance por dispositivo: la logica es agnostica (host). El cableado on-device
 * (daemon/hook) lo consume por separado; N3 permanece en modo seleccion salvo
 * que su mantenedor lo habilite explicitamente.
 *
 * El autor de la IMPLEMENTACION (s2_mrc.c) es dueno de este header y puede
 * extenderlo (p.ej. coeficiente de canal complejo para co-fase real); mantener
 * compatible la firma de s2_mrc_combine para no romper al consumidor on-device.
 */
#ifndef S2_MRC_H
#define S2_MRC_H

#include <stdint.h>
#include <stddef.h>

#define S2_MRC_MAX_CHAINS 4   /* G3 quadversity: RXDFE0..3 */

/* Bloque de banda base de una cadena: int16 intercalado I,Q,I,Q... */
typedef struct {
    const int16_t *iq;   /* 2*nsamp int16, intercalado I,Q */
    size_t         nsamp;/* muestras complejas */
    float          rssi_db;  /* RSSI/SNR por cadena (dB) -> peso */
    int            valid;    /* 0 = cadena no contribuye (enmascarada/muerta) */
} s2_mrc_chain_t;

typedef enum {
    S2_MRC_OK       =  0,
    S2_MRC_EINVAL   = -1,  /* args invalidos / nsamp inconsistente */
    S2_MRC_ENOCHAIN = -2   /* ninguna cadena valida */
} s2_mrc_status_t;

/* Las cadenas validas deben tener bloques no vacios de igual nsamp, alineados
 * por muestra y con fase relativa aproximadamente constante en el bloque.
 * Con una sola cadena valida actua como passthrough e ignora el RSSI.
 * Para MRC, el RSSI debe ser finito. Las diferencias de RSSI aproximan las de
 * SNR con un piso de ruido equivalente. Se usa como referencia el mayor RSSI
 * (el primero en caso de empate) y se omiten pares con correlacion nula.
 *
 * `out_nsamp` es la capacidad de `out` en muestras complejas (2 int16 cada una).
 * `out` puede coincidir con el inicio de un IQ de entrada. No se admite otro
 * solapamiento para MRC. `combined_gain_db` (opcional, puede ser NULL) recibe
 * la ganancia teorica frente a la mejor cadena con ruido independiente.
 * Los errores no modifican ninguna salida. */
s2_mrc_status_t s2_mrc_combine(const s2_mrc_chain_t *chains, size_t nchain,
                               int16_t *out, size_t out_nsamp,
                               float *combined_gain_db);

#endif /* S2_MRC_H */
