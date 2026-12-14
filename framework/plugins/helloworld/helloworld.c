/*
 * helloworld.c — primer plugin propio para ThirdParty (DJI Goggles 3), prueba de concepto.
 *
 * Objetivo: validar de punta a punta la cadena de inyección reversada:
 *   shim (LD_PRELOAD) -> android_dlopen_ext(nuestro .so) -> constructor ->
 *   pluginloader_connect -> register_command -> menú vía goggles-ui -> pluginloader_run.
 *
 * NO toca hardware por sí mismo. Es un DRAFT: aún NO compilado ni probado en gafas.
 *
 * Build (Android NDK r25c, aarch64; el mismo NDK con que se construyó ThirdParty):
 *   $NDK/toolchains/llvm/prebuilt/<host>/bin/aarch64-linux-android28-clang \
 *     -shared -fPIC -O2 -Wall \
 *     -I <dump>/blackbox/.../system/thirdparty/include \
 *     helloworld.c -o libthirdparty-helloworld.so
 *   (los símbolos pluginloader_* y thirdparty_gui_* se resuelven en runtime por
 *    RTLD_DEFAULT dentro de dji_glasses; no hace falta enlazar nada en build.)
 *
 * Instalar en hardware (requiere root + aprobación explícita; se presentarán los
 * comandos exactos aparte, NO ejecutar sin OK):
 *   adb push libthirdparty-helloworld.so /blackbox/system/thirdparty/lib/plugins/thirdparty-helloworld/
 *   adb push plugin.json            /blackbox/system/thirdparty/share/plugins/thirdparty-helloworld/
 *   echo /blackbox/system/thirdparty/lib/plugins/thirdparty-helloworld/libthirdparty-helloworld.so \
 *     >> /blackbox/system/thirdparty/run/preload/dji-glasses.list
 *   (reiniciar el servicio dji-glasses)
 *
 * ABI: include/pluginloader/{pluginloader,native_menu,native_widgets}.h (en claro en el dump).
 */
#include <pluginloader/pluginloader.h>
#include <pluginloader/native_menu.h>
#include <pluginloader/native_widgets.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <dlfcn.h>

#define PLUGIN_ID "thirdparty-helloworld"

static struct pluginloader_client *g_client;

/* Comando thirdparty-helloworld.ping -> {"message":...,"ok":true} */
static int ping_handler(const char *params, char *out, size_t cap, void *ctx)
{
    (void)params; (void)ctx;
    int n = snprintf(out, cap,
        "{\"message\":\"hola mundo desde nuestro plugin\",\"ok\":true}");
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

/* Página de menú propia: un texto centrado. Corre en el hilo GUI de goggles-ui.
 * Devolver 1 reemplaza la página por defecto. */
static int menu_render(const struct pl_native_menu_frame *f)
{
    if (!f || !f->widgets || f->abi != PL_NATIVE_MENU_ABI) return 0;
    const struct pl_native_widgets_v1 *w = f->widgets;
    pl_native_widget t = w->create(f->root, PL_NATIVE_TEXT);
    if (!t) return 0;
    struct pl_native_rect r = { 0, f->height / 2 - 24, f->width, 48 };
    w->bounds(t, r);
    w->font(t, PL_NATIVE_FONT_40);
    w->align(t, PL_NATIVE_ALIGN_CENTER);
    w->color(t, PL_NATIVE_RGBA(0, 255, 120, 255));
    w->text(t, "HOLA MUNDO - THIRDPARTY MOD");
    return 1;
}

static void *worker(void *arg)
{
    (void)arg;
    g_client = pluginloader_connect(PLUGIN_ID, NULL); /* NULL = socket por defecto */
    if (!g_client) return NULL;

    static const struct pluginloader_command cmd = {
        .id            = "ping",                 /* el daemon lo prefija: thirdparty-helloworld.ping */
        .title         = "Hola Mundo Ping",
        .description   = "Devuelve un saludo para validar la cadena de plugin.",
        .input_schema  = "{\"type\":\"object\"}",
        .output_schema = "{\"type\":\"object\"}",
        .flags         = PLUGINLOADER_COMMAND_READ_ONLY | PLUGINLOADER_COMMAND_WEB_SAFE,
        .timeout_ms    = 2000,
    };
    pluginloader_register_command(g_client, &cmd, ping_handler, NULL);

    /* Entrada de menú vía la API exportada por goggles-ui (resuelta por RTLD_DEFAULT).
     * goggles-ui observó flags=0x40 en su propio uso; aquí pasamos 0 y confirmamos
     * la semántica del flag en la prueba en vivo. */
    pl_native_menu_register_fn menu_register =
        (pl_native_menu_register_fn)dlsym(RTLD_DEFAULT, "thirdparty_gui_native_menu_register_v1");
    if (menu_register)
        menu_register(PL_NATIVE_MENU_ABI, 0, PLUGIN_ID, menu_render);

    pluginloader_log(g_client, PLUGINLOADER_LOG_INFO, "helloworld",
                     "plugin hola-mundo arrancado", NULL);

    pluginloader_run(g_client); /* bucle de dispatch (no retorna normalmente) */
    return NULL;
}

/* El shim ejecuta los constructores al hacer dlopen del .so (igual que font-engine). */
__attribute__((constructor))
static void helloworld_start(void)
{
    pthread_t th;
    if (pthread_create(&th, NULL, worker, NULL) == 0)
        pthread_detach(th);
}
