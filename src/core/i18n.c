/* Bilingual text catalog. The Spanish literal is the stable key so existing
 * call sites stay readable; English text is looked up at draw/format time. */
#include "i18n.h"
#include <stdint.h>
#include <string.h>

typedef struct { const char *es, *en; } VpTranslation;

static const VpTranslation translations[] = {
    /* Shell and library */
    {"Biblioteca", "Library"},
    {"Tienda", "Store"},
    {"Tiendas", "Stores"},
    {"%u tiendas instaladas", "%u stores installed"},
    {"No hay tiendas instaladas", "No stores installed"},
    {"Instala una tienda con VitaShell para verla aquí.", "Install a store with VitaShell to see it here."},
    {"Ajustes", "Settings"},
    {"Favoritos", "Favorites"},
    {"%u juegos", "%u games"},
    {"%u consolas   •   %u juegos", "%u consoles   •   %u games"},
    {"%u / %u", "%u / %u"},
    {"%s  ·  %u juegos", "%s  ·  %u games"},
    {"Sin descripción disponible.", "No description available."},
    {"Tu biblioteca te espera", "Your library awaits"},
    {"Abre Ajustes / Integraciones / RomM para conectar tu servidor.", "Open Settings / Integrations / RomM to connect your server."},
    {"No hay juegos en esta consola", "No games for this console"},
    {"Círculo vuelve a la biblioteca.", "Circle returns to the library."},
    {"Próximamente", "Coming soon"},
    {"Tu biblioteca y RomM siguen disponibles con L / R.", "Your library and RomM remain available with L / R."},

    /* Settings */
    {"Integraciones", "Integrations"},
    {"Descargas", "Downloads"},
    {"Apariencia", "Appearance"},
    {"Idioma", "Language"},
    {"Acerca de", "About"},
    {"Personaliza tu experiencia en VitaShelf Launcher.", "Customize your VitaShelf Launcher experience."},
    {"Elige el idioma de la interfaz.", "Choose the interface language."},
    {"Español", "Español"},
    {"English", "English"},
    {"Elige tu idioma", "Choose your language"},
    {"Actualización disponible", "Update available"},
    {"Actualizando VitaShelf", "Updating VitaShelf"},
    {"No se pudo actualizar VitaShelf", "VitaShelf update failed"},
    {"Espacio insuficiente en ux0:", "Not enough space on ux0:"},
    {"Aceptar", "Accept"},
    {"Omitir", "Skip"},
    {"Reintentar", "Retry"},
    {"Verificando", "Verifying"},
    {"VitaShelf se reiniciará automáticamente.", "VitaShelf will restart automatically."},
    {"Selecciona el idioma para continuar.", "Select a language to continue."},
    {"X para confirmar", "X to confirm"},
    {"No se pudo guardar el idioma", "Could not save the language"},

    /* Appearance */
    {"Azul oscuro", "Dark blue"},
    {"Violeta", "Violet"},
    {"Ondas azules", "Blue waves"},
    {"Azul claro", "Light blue"},
    {"Blanco", "White"},
    {"Claro", "Light"},
    {"Oscuro", "Dark"},
    {"Negro", "Black"},
    {"Color de texto", "Text color"},
    {"Fondo animado", "Animated wallpaper"},
    {"Activado", "On"},
    {"Desactivado", "Off"},

    /* Downloads */
    {"Todo al día", "All up to date"},
    {"Agrega un juego desde la biblioteca para descargarlo.", "Add a game from the library to download it."},
    {"En cola", "Queued"},
    {"Descargando", "Downloading"},
    {"Completada", "Completed"},
    {"Fallida", "Failed"},
    {"Cancelada", "Canceled"},
    {"Pausada", "Paused"},
    {"Desconocido", "Unknown"},
    {"%s %u%%", "%s %u%%"},
    {"%u listas · %u sin coincidencia · %u fallidas", "%u lists · %u unmatched · %u failed"},
    {"Actualizando el catálogo en segundo plano.", "Updating the catalog in the background."},

    /* Connection states */
    {"Configura el host de tu servicio de imágenes.", "Configure your image service host."},
    {"Ingresa tu API key de SteamGridDB.", "Enter your SteamGridDB API key."},
    {"Selecciona Probar conexión para verificar la configuración.", "Select Test connection to verify the settings."},
    {"Comprobando la conexión...", "Checking the connection..."},
    {"Conectado correctamente.", "Connected successfully."},
    {"El servicio rechazó la conexión. Revisa el host.", "The service rejected the connection. Check the host."},
    {"API key inválida o sin permisos. Revisa la clave.", "Invalid or unauthorized API key. Check the key."},
    {"Límite de solicitudes alcanzado. Reintenta más tarde.", "Rate limit reached. Try again later."},
    {"Respuesta no válida. Revisa el host y el servicio.", "Invalid response. Check the host and service."},
    {"No se pudo conectar. Revisa la red y reintenta.", "Could not connect. Check your network and try again."},
    {"Sin datos de conexión.", "No connection data."},

    /* Integration rows */
    {"Probar conexión", "Test connection"},
    {"Sincronizar carátulas", "Sync artwork"},
    {"X para configurar el host", "X to configure the host"},
    {"X para ingresar tu API key", "X to enter your API key"},
    {"Verifica /health en tu servicio", "Check /health on your service"},
    {"Verifica la API key y la conexión", "Check the API key and connection"},
    {"Carátulas para juegos de Vita y ROMs de carpetas locales", "Covers for Vita games and ROMs in local folders"},
    {"Servicio compartido por RomM y SteamGridDB. Las imágenes se guardan en la Vita.", "Shared by RomM and SteamGridDB. Images are stored on the Vita."},
    {"Obtén tu API key en steamgriddb.com/profile/preferences/api. Configura también Image Service.", "Get your API key at steamgriddb.com/profile/preferences/api. Also configure Image Service."},
    {"URL del servidor", "Server URL"},
    {"Pair code", "Pair code"},
    {"Sincronizar ahora", "Sync now"},
    {"Sincronizar metadata", "Sync metadata"},
    {"X para configurar", "X to configure"},
    {"Código ingresado; Triángulo para canjear", "Code entered; Triangle to redeem"},
    {"X para ingresar el código de 8 caracteres", "X to enter the 8-character code"},
    {"Vinculado; no necesitas otro código", "Paired; no other code needed"},
    {"Espera a que termine la comprobación", "Wait for the check to finish"},
    {"Actualiza el catálogo en segundo plano", "Update the catalog in the background"},
    {"Descarga y prepara las imágenes", "Download and prepare the images"},
    {"Configura la URL y genera un pair code en RomM.", "Set the URL and generate a pair code in RomM."},
    {"RomM conectado correctamente.", "RomM connected successfully."},
    {"Comprobando la conexión con RomM...", "Checking the RomM connection..."},
    {"El token ya no funciona. Ingresa un nuevo pair code.", "The token no longer works. Enter a new pair code."},
    {"El token no tiene permisos de lectura. Revisa RomM.", "The token lacks read permissions. Check RomM."},
    {"No se pudo verificar RomM. Revisa la red y reintenta.", "Could not verify RomM. Check your network and try again."},

    /* Sync status */
    {"RomM: catálogo", "RomM: catalog"},
    {"RomM: metadata", "RomM: metadata"},
    {"SteamGridDB: carátulas", "SteamGridDB: artwork"},
    {"Sincronización", "Sync"},
    {"Comprobando", "Checking"},
    {"Procesando", "Processing"},
    {"Guardando", "Saving"},
    {"En espera", "Waiting"},
    {"%s · %s · %u%% (%u/%u)", "%s · %s · %u%% (%u/%u)"},
    {"%s · %s · %u procesados", "%s · %s · %u processed"},
    {"Sin sincronizar", "Not synced"},
    {"Sin datos", "No data"},

    /* About */
    {"Buscar actualizaciones", "Check for updates"},
    {"Buscando…", "Checking…"},
    {"VitaShelf está actualizado", "VitaShelf is up to date"},
    {"No se pudieron buscar actualizaciones. Inténtalo de nuevo", "Could not check for updates. Try again"},
    {"Actualizaciones disponibles solo en versiones oficiales", "Updates are only available on official releases"},
    {"Libre: %.1f GiB / %.1f GiB", "Free: %.1f GiB / %.1f GiB"},
    {"Descargas: ux0:data/vitashelflauncher/downloads/", "Downloads: ux0:data/vitashelflauncher/downloads/"},
    {"Imágenes: ux0:data/vitashelflauncher/cache/covers/", "Images: ux0:data/vitashelflauncher/cache/covers/"},
    {"PSP ISO: ux0:pspemu/ISO/", "PSP ISO: ux0:pspemu/ISO/"},
    {"Servidor: %.*s", "Server: %.*s"},
    {"Catálogo: %u juegos", "Catalog: %u games"},
    {"Catálogo: Sin sincronizar", "Catalog: Not synced"},
    {"Última sincronización: %s", "Last sync: %s"},

    /* Modals */
    {"Quitar de Favoritos", "Remove from Favorites"},
    {"Añadir a Favoritos", "Add to Favorites"},
    {"Ocultar juego", "Hide game"},
    {"Mostrar juego", "Show game"},
    {"Cerrar", "Close"},
    {"Ocultar juegos ocultos", "Hide hidden games"},
    {"Mostrar juegos ocultos", "Show hidden games"},
    {"Mostrar todos los juegos", "Show all games"},
    {"Solo juegos descargados", "Downloaded games only"},
    {"Acciones del juego", "Game actions"},
    {"Núcleo arcade", "Arcade core"},
    {"Emulador 3DS", "3DS emulator"},
    {"Filtros de biblioteca", "Library filters"},
    {"Opciones de plataforma", "Platform options"},
    {"Ocultar plataforma", "Hide platform"},
    {"Añadir plataforma", "Add new platform"},
    {"Establecer ruta personalizada", "Set custom path"},
    {"Cambiar ruta personalizada", "Change custom path"},
    {"Quitar ruta personalizada", "Remove custom path"},
    {"¿Quitar ruta?", "Remove path?"},
    {"Volver a explorar", "Rescan folder"},
    {"Seleccionar carpeta", "Select ROM folder"},
    {"Usar carpeta", "Select folder"},
    {"Almacenamiento", "Storage"},
    {"Sin carpetas", "No folders"},
    {"Búsqueda de ROM locales", "Scanning local ROMs"},
    {"ROM locales", "Local ROMs"},
    {"No se pudieron leer todas las carpetas", "Some folders could not be read"},
    {"ROM no disponible. Vuelve a explorar la carpeta.", "ROM unavailable. Rescan the folder."},
    {"PSP: solo ux0:pspemu/ISO sin subcarpetas", "PSP: ux0:pspemu/ISO only, no subfolders"},
    {"No se pudo guardar la ruta", "Could not save path"},
    {"No se pudo abrir la carpeta", "Could not open folder"},
    {"Mostrar plataforma", "Show platform"},
    {"No se pudo ocultar la plataforma: límite alcanzado", "Could not hide platform: limit reached"},
    {"Volver", "Back"},
    {"Núcleo arcade…", "Arcade core…"},
    {"Emulador 3DS…", "3DS emulator…"},
    {"Automático", "Automatic"},
    {"Elegir", "Choose"},
    {"Activar", "Activate"},
    {"Sincronizar estados", "Savestate sync"},
    {"Sincronizar estados…", "Savestate sync…"},
    {"Partidas y estados…", "Saves & states…"},
    {"Sincronizar partidas", "In-game save sync"},
    {"L  Partidas", "L  Saves"},
    {"Estados  R", "States  R"},
    {"Cargando partidas…", "Loading saves…"},
    {"No hay partidas remotas", "No remote saves"},
    {"En esta Vita — partida del juego", "On this Vita — in-game save"},
    {"Partida del juego", "In-game save"},
    {"Comprobando la ruta de guardado…", "Checking save path…"},
    {"No hay partida local; guarda dentro del juego primero.", "No local save; save in-game first."},
    {"Guarda y cierra el juego antes de transferir.", "Save and close the game before transferring."},
    {"Este perfil de lanzamiento no admite partidas guardadas.", "This launch profile does not support in-game saves."},
    {"Este perfil de lanzamiento no admite estados. Puedes usar la pestaña Partidas si está disponible.", "This launch profile does not support snapshots. Use the Saves tab if available."},
    {"Emulador desconocido", "Unknown emulator"},
    {"Formato de partida incompatible con este perfil.", "Save format is incompatible with this profile."},
    {"Emulador o formato de estado incompatible.", "Incompatible snapshot emulator or format."},
    {"Página %u de %u", "Page %u of %u"},
    {"ZIP de la partida: datos, metadatos y datos extra del juego.", "Save ZIP: game data, metadata and title-specific extra data."},
    {"Partida .sav sin convertir. El juego y el formato deben coincidir.", "Unconverted .sav file. The game and save format must match."},
    {"Guarda y cierra el juego. Usa la misma versión del emulador; no se convierten estados.", "Save and close the game. Match emulator versions; snapshots are not converted."},
    {"Usa el mismo juego y formato. Guarda y cierra el juego primero.", "Use the same game and format. Save and close the game first."},
    {"Usa la misma versión del emulador. Cierra el juego primero.", "Use the same emulator version. Close the game first."},
    {"Solo SRAM sin comprimir (.srm/.sav). El juego y el formato deben coincidir.", "Raw SRAM only (.srm/.sav). The game and save format must match."},
    {"Formato no compatible: se requiere .srm o .sav", "Unsupported format: .srm or .sav required"},
    {"Subir partida", "Upload save"},
    {"Descargar partida", "Download save"},
    {"¿Descargar la partida del juego?", "Download in-game save?"},
    {"¿Subir la partida del juego?", "Upload in-game save?"},
    {"Reemplazará la partida local. La copia de RomM no cambiará.", "This replaces the local save. The RomM copy stays unchanged."},
    {"Usa el mismo juego y un formato SRAM compatible.", "Use the same game and a compatible SRAM format."},
    {"Partida descargada en esta Vita", "Save downloaded to this Vita"},
    {"No se pudo reemplazar la partida local", "Could not replace the local save"},
    {"Partida subida como una nueva copia en RomM", "Save uploaded as a new copy in RomM"},
    {"Partida sobrescrita en RomM", "Save overwritten in RomM"},
    {"Transferencias manuales", "Manual transfers"},
    {"RetroArch", "RetroArch"},
    {"Sin vista previa", "No preview"},
    {"RomM — %u de %u%s", "RomM — %u of %u%s"},
    {"Núcleo desconocido", "Unknown core"},
    {"Archivo remoto no disponible", "Remote file unavailable"},
    {"Cargando estados…", "Loading states…"},
    {"No hay estados remotos", "No remote states"},
    {"En esta Vita — estados", "On this Vita — snapshots"},
    {"Ranura %u", "Slot %u"},
    {"Ranura vacía", "Empty slot"},
    {"Transfiriendo… Espera a que termine.", "Transferring… Please wait."},
    {"Usa el mismo núcleo y una versión de estado compatible.", "Use the same core and a compatible state version."},
    {"Subir estado", "Upload state"},
    {"Descargar estado", "Download state"},
    {"Actualizar", "Refresh"},
    {"¿Descargar en la ranura %u?", "Download into slot %u?"},
    {"¿Subir la ranura %u?", "Upload slot %u?"},
    {"Reemplazará esta ranura local. El estado de RomM no cambiará.", "This replaces the local slot. The RomM state stays unchanged."},
    {"Se creará una nueva copia en RomM. Las copias anteriores no cambiarán.", "A new copy will be created in RomM. Existing copies stay unchanged."},
    {"Núcleo desconocido: compatibilidad no verificada.", "Unknown core: compatibility has not been verified."},
    {"Núcleo distinto: puede que no cargue. ¿Descargar de todos modos?", "Different core: it may not load. Download anyway?"},
    {"Nueva copia", "New copy"},
    {"Sobrescribir", "Overwrite"},
    {"Se sobrescribirá: %s", "Will overwrite: %s"},
    {"Crea una copia nueva o sobrescribe la copia remota seleccionada. Círculo cancela.", "Create a new copy or overwrite the selected remote copy. Circle cancels."},
    {"Confirmar", "Confirm"},
    {"Cancelar", "Cancel"},
    {"Hay otra tarea en curso. Triángulo para reintentar.", "Another task is running. Triangle retries."},
    {"Hay otra tarea en curso. Reintentando automáticamente...", "Another task is running. Retrying automatically..."},
    {"No se pudo iniciar la sincronización. Triángulo para reintentar.", "Could not start sync. Triangle retries."},
    {"El juego o servidor cambió. Vuelve a abrir esta pantalla.", "Game or server changed. Reopen this screen."},
    {"Conecta RomM en Ajustes para sincronizar estados.", "Connect RomM in Settings to sync states."},
    {"Estado descargado en la ranura %u", "State downloaded into slot %u"},
    {"No se pudo reemplazar la ranura %u", "Could not replace slot %u"},
    {"Estado subido como una nueva copia en RomM", "State uploaded as a new copy in RomM"},
    {"Estado sobrescrito en RomM", "State overwritten in RomM"},
    {"sincronización de estados", "savestate sync"},
    {"Error de estados: %s", "Savestate error: %s"},
    {"Revisa la ruta y la configuración de RetroArch.", "Check the RetroArch path and configuration."},
    {"La solicitud falló. Actualiza antes de reintentar una subida.", "The request failed. Refresh before retrying an upload."},
    {"No se puede leer o reemplazar la ranura. Revisa el almacenamiento.", "Cannot read or replace the slot. Check storage."},

    /* Footer actions */
    {"Descargar", "Download"},
    {"Abrir", "Open"},
    {"Cambiar sección", "Change section"},
    {"Jugar", "Play"},
    {"Instalar", "Install"},
    {"Cancelar / Reintentar", "Cancel / Retry"},
    {"Activar / Desactivar", "Enable / Disable"},
    {"Cambiar color", "Change color"},
    {"Aplicar fondo", "Apply wallpaper"},
    {"Seleccionar", "Select"},
    {"Vista", "View"},
    {"Opciones", "Options"},
    {"Filtros", "Filters"},
    {"Quitar", "Remove"},
    {"Guardar", "Save"},

    /* Dates */
    {"Ene", "Jan"}, {"Feb", "Feb"}, {"Mar", "Mar"}, {"Abr", "Apr"},
    {"May", "May"}, {"Jun", "Jun"}, {"Jul", "Jul"}, {"Ago", "Aug"},
    {"Sep", "Sep"}, {"Oct", "Oct"}, {"Nov", "Nov"}, {"Dic", "Dec"},
    {"Dom", "Sun"}, {"Lun", "Mon"}, {"Mié", "Wed"}, {"Jue", "Thu"},
    {"Vie", "Fri"}, {"Sáb", "Sat"},
    {"%s %u %s", "%s %u %s"},

    /* Background job labels */
    {"búsqueda de juegos instalados", "installed game scan"},
    {"comprobación de RomM", "RomM check"},
    {"sincronización del catálogo", "catalog sync"},
    {"canje del código de RomM", "RomM code redemption"},
    {"sincronización de metadata", "metadata sync"},
    {"sincronización de SteamGridDB", "SteamGridDB sync"},
    {"comprobación de SteamGridDB", "SteamGridDB check"},
    {"comprobación de Image Service", "Image Service check"},
    {"descarga de un juego", "game download"},
    {"instalación de homebrew", "homebrew install"},
    {"finalización de la tarea anterior", "previous task cleanup"},
    {"RomM: conexión", "RomM: connection"},
    {"SteamGridDB: conexión", "SteamGridDB: connection"},
    {"Image Service: conexión", "Image Service: connection"},

    /* Progress details */
    {"RomM: catálogo — %s", "RomM: catalog — %s"},
    {"completado.", "completed."},
    {"completado con errores", "completed with errors"},
    {"RomM: metadata — completado con errores · %u/%u carátulas · %u con error", "RomM: metadata — completed with errors · %u/%u covers · %u with errors"},
    {"fallido. Revisa RomM y la red.", "failed. Check RomM and your network."},
    {"SteamGridDB: carátulas — %s · %u listas · %u sin coincidencia · %u fallidas%s", "SteamGridDB: artwork — %s · %u lists · %u unmatched · %u failed%s"},
    {"RomM: metadata — %s · %u/%u carátulas%s", "RomM: metadata — %s · %u/%u covers%s"},
    {"API key inválida o sin permisos; revisa la clave.", "Invalid or unauthorized API key; check the key."},
    {"Límite de solicitudes alcanzado; reintenta más tarde.", "Rate limit reached; try again later."},
    {"No se pudo conectar; revisa la red y reintenta.", "Could not connect; check your network and try again."},
    {"SteamGridDB: carátulas — fallido. %s", "SteamGridDB: artwork — failed. %s"},
    {"RomM: catálogo — fallido. %s", "RomM: catalog — failed. %s"},
    {"El token ya no funciona; ingresa un nuevo pair code en RomM.", "The token no longer works; enter a new pair code in RomM."},
    {"El token no tiene permisos de lectura; revisa RomM.", "The token lacks read permissions; check RomM."},
    {"En espera de: %s. El código se canjeará automáticamente.", "Waiting for: %s. The code will be redeemed automatically."},

    /* Notifications */
    {"No se pudo guardar el catálogo", "Could not save the catalog"},
    {"Canjeando código y sincronizando catálogo", "Redeeming code and syncing catalog"},
    {"No se pudo iniciar el canje de RomM; reintenta con Triángulo", "Could not start RomM redemption; retry with Triangle"},
    {"%s — iniciado", "%s — started"},
    {"%s — fallido: no se pudo iniciar", "%s — failed: could not start"},
    {"%s — fallido: ya hay una tarea pendiente; espera a que termine", "%s — failed: another task is pending; wait for it to finish"},
    {"%s — en cola (%s)", "%s — queued (%s)"},
    {"El canje de RomM ya está en curso; espera a que termine", "RomM redemption is already in progress; wait for it to finish"},
    {"Canje de RomM en cola: %s", "RomM redemption queued: %s"},
    {"No se pudo iniciar la descarga", "Could not start the download"},
    {"Descarga pausada; X para reanudar", "Download paused; X to resume"},
    {"Límite de biblioteca: %u juegos omitidos", "Library limit: %u games skipped"},
    {"%s — %s", "%s — %s"},
    {"SteamGridDB: carátulas — completado · %u/%u listas (%u sin coincidencia)", "SteamGridDB: artwork — completed · %u/%u lists (%u unmatched)"},
    {"SteamGridDB: carátulas — fallido · %u/%u listas; revisa Integraciones", "SteamGridDB: artwork — failed · %u/%u lists; check Integrations"},
    {"RomM: conexión — fallido: no se pudo guardar la configuración", "RomM: connection — failed: could not save settings"},
    {"%s — fallido: %.140s", "%s — failed: %.140s"},
    {"RomM: catálogo — completado · %u juegos", "RomM: catalog — completed · %u games"},
    {"RomM: catálogo — %u juegos remotos omitidos", "RomM: catalog — %u remote games skipped"},
    {"RomM: metadata — completado · %u/%u carátulas", "RomM: metadata — completed · %u/%u covers"},
    {"Descarga cancelada", "Download canceled"},
    {"Fallo la descarga: %.120s", "Download failed: %.120s"},
    {"Descarga finalizada: %.120s", "Download finished: %.120s"},
    {"Instalacion finalizada; revisa LiveArea", "Install finished; check LiveArea"},
    {"Valor inválido; usa un host HTTP(S) para Image Service", "Invalid value; use an HTTP(S) host for Image Service"},
    {"No se pudo guardar la configuración", "Could not save the settings"},
    {"No se pudo guardar la configuracion", "Could not save the settings"},
    {"Configuración guardada; selecciona Probar conexión", "Settings saved; select Test connection"},
    {"%s actualizado; Triangulo guarda y sincroniza", "%s updated; Triangle saves and syncs"},
    {"No se pudo guardar la apariencia", "Could not save the appearance"},
    {"%s descarga: %.110s", "%s download: %.110s"},
    {"Reanudando", "Resuming"},
    {"Reintentando", "Retrying"},
    {"Cancelando descarga", "Canceling download"},
    {"Descarga eliminada de la cola", "Download removed from the queue"},
    {"No se pudo abrir el teclado de PS Vita", "Could not open the PS Vita keyboard"},
    {"Configura la API key de SteamGridDB y el host de Image Service", "Configure the SteamGridDB API key and Image Service host"},
    {"%s — fallido: revisa la configuración", "%s — failed: check the settings"},
    {"Presiona X otra vez para instalar %.150s", "Press X again to install %.150s"},
    {"Instalacion iniciada: %.110s", "Install started: %.110s"},
    {"%s — en curso (%s); reintenta cuando termine", "%s — in progress (%s); retry when it finishes"},
    {"No se pudo instalar el complemento PSP", "Could not install the PSP plugin"},
    {"Complemento PSP instalado; pulsa X para jugar", "PSP plugin installed; press X to play"},
    {"No se pudo abrir Adrenaline; verifica que este instalado", "Could not open Adrenaline; check that it is installed"},
    {"No se pudo abrir %.100s; verifica que sigue instalado", "Could not open %.100s; check that it is still installed"},
    {"Sin emulador para %.40s; agrega launch_%.40s=<titleid>[:<core>] en config.ini", "No emulator for %.40s; add launch_%.40s=<titleid>[:<core>] in config.ini"},
    {"Instala DSVita (DSVITA000) para abrir juegos DS", "Install DSVita (DSVITA000) to open DS games"},
    {"Instala Azahar Vita (AZAHARPSV) para abrir juegos 3DS", "Install Azahar Vita (AZAHARPSV) to open 3DS games"},
    {"No se pudo preparar el lanzamiento", "Could not prepare the launch"},
    {"No se pudo abrir %.32s; verifica que el emulador este instalado", "Could not open %.32s; check that the emulator is installed"},
    {"Esta ROM tiene varios archivos; descargala desde RomM y extraela en el emulador", "This ROM has multiple files; download it from RomM and extract it in the emulator"},
    {"RomM no expuso un archivo descargable para esta ROM", "RomM did not expose a downloadable file for this ROM"},
    {"Se necesita la carpeta ux0:data/dsvita para descargar juegos NDS", "The ux0:data/dsvita folder is required to download NDS games"},
    {"No se pudo preparar el nombre de descarga", "Could not prepare the download name"},
    {"No se pudo encolar: ya existe o la cola esta llena", "Could not queue: already present or the queue is full"},
    {"Descarga iniciada: %.110s", "Download started: %.110s"},
    {"Este elemento no tiene un archivo ejecutable", "This item has no executable file"},
    {"No se pudo guardar la biblioteca", "Could not save the library"},
    {"No se pudo guardar el núcleo arcade", "Could not save the arcade core"},
    {"Núcleo arcade: automático", "Arcade core: automatic"},
    {"Núcleo arcade: %s", "Arcade core: %s"},
    {"No se pudo guardar el emulador 3DS", "Could not save the 3DS emulator"},
    {"Emulador 3DS: automático", "3DS emulator: automatic"},
    {"Emulador 3DS: %s", "3DS emulator: %s"},
    {"Instala Azahar MH4U (AZAHMH4UB) para abrir juegos 3DS", "Install Azahar MH4U (AZAHMH4UB) to open 3DS games"},
    {"No se pudo guardar la vista", "Could not save the view"},
    {"No se pudo iniciar sesión con el servicio de imágenes", "Could not sign in to the image service"},

    /* Backend errors */
    {"sin detalle", "no detail"},
    {"No se pudo instalar el complemento PSP en seplugins: %s (0x%08X)", "Could not install the PSP plugin in seplugins: %s (0x%08X)"},
    {"Respuesta demasiado grande (%u KiB); revisa network.log", "Response too large (%u KiB); check network.log"},
    {"Red: %s", "Network: %s"},
    {"HTTP 422: %.96s", "HTTP 422: %.96s"},
    {"HTTP %ld", "HTTP %ld"},
    {"No se pudo preparar la extraccion PSP", "Could not prepare the PSP extraction"},
    {"No se pudo abrir el ZIP de la ROM PSP", "Could not open the PSP ROM ZIP"},
    {"El ZIP de la ROM PSP tiene una cantidad de archivos invalida", "The PSP ROM ZIP has an invalid file count"},
    {"La imagen PSP del ZIP es demasiado grande", "The PSP image in the ZIP is too large"},
    {"El ZIP contiene mas de una imagen ISO/CSO", "The ZIP contains more than one ISO/CSO image"},
    {"El ZIP no contiene una imagen ISO/CSO", "The ZIP contains no ISO/CSO image"},
    {"No se pudo preparar la ruta de extraccion PSP", "Could not prepare the PSP extraction path"},
    {"No se pudo crear el directorio ISO de PSP", "Could not create the PSP ISO directory"},
    {"No se pudo iniciar la extraccion PSP", "Could not start the PSP extraction"},
    {"Falló la lectura del ZIP PSP", "Failed to read the PSP ZIP"},
    {"No se pudo escribir la imagen PSP extraida", "Could not write the extracted PSP image"},
    {"No se pudo cerrar la imagen PSP extraida", "Could not close the extracted PSP image"},
    {"No se pudo instalar la imagen PSP extraida", "Could not install the extracted PSP image"},
    {"No se pudo preparar la extraccion NDS", "Could not prepare the NDS extraction"},
    {"No se pudo abrir el ZIP de la ROM NDS", "Could not open the NDS ROM ZIP"},
    {"El ZIP de la ROM NDS tiene una cantidad de archivos invalida", "The NDS ROM ZIP has an invalid file count"},
    {"La ROM NDS del ZIP es demasiado grande", "The NDS ROM in the ZIP is too large"},
    {"El ZIP contiene mas de una ROM NDS", "The ZIP contains more than one NDS ROM"},
    {"El ZIP no contiene una ROM NDS", "The ZIP contains no NDS ROM"},
    {"No se pudo preparar la ruta de extraccion NDS", "Could not prepare the NDS extraction path"},
    {"No se pudo crear el directorio de ROMs NDS", "Could not create the NDS ROMs directory"},
    {"No se pudo iniciar la extraccion NDS", "Could not start the NDS extraction"},
    {"Falló la lectura del ZIP NDS", "Failed to read the NDS ZIP"},
    {"No se pudo escribir la ROM NDS extraida", "Could not write the extracted NDS ROM"},
    {"No se pudo cerrar la ROM NDS extraida", "Could not close the extracted NDS ROM"},
    {"No se pudo instalar la ROM NDS extraida", "Could not install the extracted NDS ROM"},
    {"No se encontro el complemento PSP incluido en VitaShelf", "Could not find the PSP plugin bundled with VitaShelf"},
    {"No se pudo habilitar el complemento PSP en vsh.txt", "Could not enable the PSP plugin in vsh.txt"},
    {"No se pudo habilitar el complemento PSP en EPIplugins.txt", "Could not enable the PSP plugin in EPIplugins.txt"},
    {"No se pudo habilitar el complemento PSP en plugins.txt", "Could not enable the PSP plugin in plugins.txt"},
    {"No se pudo crear la lista de complementos PSP", "Could not create the PSP plugin list"},
    {"La ruta ISO/CSO de PSP no es valida para Adrenaline", "The PSP ISO/CSO path is not valid for Adrenaline"},
    {"No se pudo leer el reloj de PS Vita", "Could not read the PS Vita clock"},
    {"No se pudo preparar la solicitud de arranque PSP", "Could not prepare the PSP launch request"},
    {"No se pudo formar la solicitud de arranque PSP", "Could not format the PSP launch request"},
    {"No se pudo crear la solicitud de arranque PSP", "Could not create the PSP launch request"},
    {"No se pudo escribir la solicitud de arranque PSP", "Could not write the PSP launch request"},
    {"No se pudo publicar la solicitud de arranque PSP", "Could not publish the PSP launch request"},
    {"Imagen original supera 8 MiB", "Original image exceeds 8 MiB"}
};

static VpLanguage language = VP_LANG_NONE;
static struct { const char *source; const char *translated; } cache[64];

bool vp_language_parse(const char *value, VpLanguage *result) {
    if (value == NULL || result == NULL) return false;
    if (strcmp(value, "es") == 0) { *result = VP_LANG_ES; return true; }
    if (strcmp(value, "en") == 0) { *result = VP_LANG_EN; return true; }
    return false;
}

const char *vp_language_code(VpLanguage value) {
    return value == VP_LANG_EN ? "en" : "es";
}

const char *vp_language_label(VpLanguage value) {
    return value == VP_LANG_EN ? "English" : "Español";
}

void vp_language_set(VpLanguage value) {
    size_t i;
    language = value;
    for (i = 0; i < sizeof(cache) / sizeof(cache[0]); i++) cache[i].source = NULL;
}

VpLanguage vp_language_current(void) {
    return language;
}

bool vp_language_configured(void) {
    return language == VP_LANG_ES || language == VP_LANG_EN;
}

const char *vp_tr_lookup(const char *source) {
    size_t i;
    if (source == NULL) return NULL;
    for (i = 0; i < sizeof(translations) / sizeof(translations[0]); i++)
        if (strcmp(translations[i].es, source) == 0) return translations[i].en;
    return NULL;
}

const char *vp_tr(const char *source) {
    size_t slot;
    const char * english;
    if (source == NULL || language != VP_LANG_EN) return source;
    slot = (size_t)(uintptr_t)source % (sizeof(cache) / sizeof(cache[0]));
    if (cache[slot].source == source) return cache[slot].translated;
    english = vp_tr_lookup(source);
    cache[slot].source = source;
    cache[slot].translated = english != NULL ? english : source;
    return cache[slot].translated;
}

size_t vp_tr_entry_count(void) {
    return sizeof(translations) / sizeof(translations[0]);
}

const char *vp_tr_entry_source(size_t index) {
    return index < vp_tr_entry_count() ? translations[index].es : NULL;
}

const char *vp_tr_entry_english(size_t index) {
    return index < vp_tr_entry_count() ? translations[index].en : NULL;
}
