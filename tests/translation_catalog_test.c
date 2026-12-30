#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "support/translate.h"

#include "ground_ops_state.h"

typedef struct {
    const char *language;
    const char *active;
    const char *parking_brake;
    const char *extra_large;
    const char *auto_disconnect;
    const char *auto_expand;
    const char *interface_label;
    const char *legacy_interface;
    const char *display_marshaller;
} translation_expectation_t;

static const translation_expectation_t expectations[] = {
    {"de", "AKTIV", "Parkbremse setzen", "Sehr groß",
        "Am Ende automatisch trennen",
        "Bei Pilotenaktionen automatisch erweitern",
        "Pushback-Benutzeroberfläche", "Klassische magische Quadrate",
        "Marshaller anzeigen"},
    {"es", "ACTIVO", "Aplique el freno de estacionamiento", "Muy grande",
        "Desconectar automática cuando termine",
        "Expandir automáticamente para acciones del piloto",
        "Interfaz de retroceso", "Cuadrados mágicos clásicos",
        "Mostrar señalero"},
    {"fr", "ACTIF", "Serrez le frein de parking", "Très grande",
        "Déconnexion automatique une fois terminé",
        "Développer automatiquement pour les actions du pilote",
        "Interface de repoussage", "Carrés magiques classiques",
        "Afficher le signaleur"},
    {"it", "ATTIVO", "Inserire il freno di stazionamento", "Molto grande",
        "Disconnessione automatica al termine",
        "Espandi automaticamente per le azioni del pilota",
        "Interfaccia pushback", "Quadrati magici classici",
        "Mostra il marshaller"},
    {"pt", "ATIVO", "Acione o travão de estacionamento", "Muito grande",
        "Desconexão automática quando terminar",
        "Expandir automaticamente para ações do piloto",
        "Interface de pushback", "Quadrados mágicos clássicos",
        "Mostrar o sinaleiro"},
    {"pt_BR", "ATIVO", "Acione o freio de estacionamento", "Muito grande",
        "Desconexão automática quando terminar",
        "Expandir automaticamente para ações do piloto",
        "Interface de pushback", "Quadrados mágicos clássicos",
        "Exibir o balizador"},
    {"ru", "АКТИВНО", "Установите стояночный тормоз", "Очень большой",
        "Автоматически отключить при завершении.",
        "Автоматически разворачивать для действий пилота",
        "Интерфейс буксировки", "Классические магические квадраты",
        "Показывать сигнальщика"},
    {"zh", "进行中", "设置停机刹车", "特大",
        "完成時自動斷開連接。",
        "需要飛行員操作時自動展開", "推出界面", "傳統魔方按鈕",
        "顯示引導員"},
    {"zh_CN", "进行中", "设置停留刹车", "特大",
        "完成时自动断开连接",
        "需要飞行员操作时自动展开", "推出界面", "传统快捷按钮",
        "展示引导员"}
};

static const char *const eyebrow_msgids[] = {
    "REVIEW", "COMPLETE", "PILOT ACTION", "ACTIVE", "WAITING",
    "GROUND CREW", "ACTION", "HOLD", "CONFIRMED", "READY", "CLEAR",
    "STANDBY"
};

void
XPLMDebugString(const char *message)
{
    (void)message;
}

void
log_impl(const char *filename, int line, const char *format, ...)
{
    va_list args;

    (void)fprintf(stderr, "%s:%d: ", filename, line);
    va_start(args, format);
    (void)vfprintf(stderr, format, args);
    va_end(args);
    (void)fputc('\n', stderr);
}

static bool
check_translation(const char *msgid, const char *expected)
{
    const char *actual = acfutils_xlate(msgid);

    if (strcmp(actual, expected) == 0)
        return (true);
    (void)fprintf(stderr, "translation mismatch for '%s': '%s' != '%s'\n",
        msgid, actual, expected);
    return (false);
}

int
main(int argc, char **argv)
{
    char path[1024];

    if (argc != 2) {
        (void)fprintf(stderr, "usage: %s REPOSITORY_ROOT\n", argv[0]);
        return (2);
    }

    for (size_t index = 0;
        index < sizeof (expectations) / sizeof (expectations[0]); index++) {
        const translation_expectation_t *expectation = &expectations[index];

        (void)snprintf(path, sizeof (path), "%s/data/po/%s/strings.po",
            argv[1], expectation->language);
        if (!acfutils_xlate_init(path)) {
            (void)fprintf(stderr, "failed to load %s\n", path);
            return (1);
        }
        if (!check_translation("ACTIVE", expectation->active) ||
            !check_translation("Set the parking brake",
                expectation->parking_brake) ||
            !check_translation("Extra large", expectation->extra_large) ||
            !check_translation("Auto disconnect when done",
                expectation->auto_disconnect) ||
            !check_translation("Auto-expand for pilot actions",
                expectation->auto_expand) ||
            !check_translation("Pushback interface",
                expectation->interface_label) ||
            !check_translation("Legacy magic squares",
                expectation->legacy_interface) ||
            !check_translation("Display marshaller",
                expectation->display_marshaller) ||
            !check_translation("METAR -- | ATIS --",
                "METAR -- | ATIS --")) {
            acfutils_xlate_fini();
            return (1);
        }
        for (size_t msg_index = 0; msg_index < sizeof (eyebrow_msgids) /
            sizeof (eyebrow_msgids[0]); msg_index++) {
            const char *translated = acfutils_xlate(
                eyebrow_msgids[msg_index]);

            if (strlen(translated) >= GROUND_OPS_EYEBROW_LEN) {
                (void)fprintf(stderr,
                    "%s eyebrow translation is too long: %s\n",
                    expectation->language, translated);
                acfutils_xlate_fini();
                return (1);
            }
        }
        acfutils_xlate_fini();
    }

    puts("translation catalog tests passed");
    return (0);
}
