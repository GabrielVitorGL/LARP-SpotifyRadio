# Spotify Radio Setup

Prototipo experimental para Windows x64. Abre el EXE incluido en la raíz del ZIP, elige el idioma y confirma la ruta de LARP. Si no aparece, usa **Examinar**. Elige **Instalar** para una copia limpia o **Actualizar** para conservar la configuración de una instalación gestionada. La carpeta del juego se puede elegir si falta `game-dir.txt`.

Cierra LARP y reproduce una canción en Spotify de escritorio en **Este equipo**. Pulsa **Configurar audio** para ver la salida principal de Windows, las alternativas y qué salida usa Spotify. En **Abrir mezclador**, asigna solo Spotify a una alternativa físicamente silenciosa y deja LARP en la salida principal. Pulsa **Confirmar y probar**. El instalador comprueba la ruta y reproduce unos tres segundos de la canción por la salida principal a volumen bajo. Confirma si la escuchaste antes de abrir LARP.

**Repetir prueba** comprueba la configuración actual. Puedes volver a **Configurar audio** y confirmar otra salida sin reinstalar. Si la prueba previa suena pero el juego queda en silencio, cierra LARP después del intento y usa **Diagnosticar**. El JSON contiene estados, códigos y contadores. Los nombres de canciones, rutas, identificadores y nombres de dispositivos quedan fuera. **Desinstalar** restaura los recursos respaldados y retira Spotify Radio.

## Arquitectura

- **Interfaz.** Windows Forms sobre el .NET Framework de Windows. La ventana y el progreso permanecen activos mientras trabajan los procesos auxiliares. La aplicación opera con los permisos del usuario que la abre.
- **Motor.** Se incrustan Node.js x64 y el instalador v1.1.2 junto a sus dos módulos locales. El adaptador de compilación añade consultas de estado, fases de progreso y verificación de audio. Las transacciones, la validación de hashes, la configuración de salida y las restauraciones siguen usando el motor existente.
- **Detección.** Busca instalaciones cerca del ejecutable, en ubicaciones habituales, en el registro de desinstalación y entre procesos LARP activos. Valida `larp.exe` y ofrece selección cuando encuentra varias instalaciones. Las rutas no convencionales se pueden elegir manualmente.
- **Audio.** Un auxiliar de configuración incluido únicamente en el EXE reutiliza la inspección Core Audio y la activación WASAPI del código estable. La prueba usa el flujo real de Spotify, limita la reproducción XAudio2 a unos segundos y se detiene si cambia la ruta. La confirmación guarda solo la salida del mod en el INI. El auxiliar del juego de v1.1.2 se distribuye sin cambios.
- **Diagnóstico.** El exportador procesa expresiones acotadas sobre los últimos fragmentos de los registros de carga, ViceHook, metadatos y audio. El archivo exportado contiene un esquema fijo de valores técnicos y el resultado de la última prueba de esta ventana.
- **Distribución.** El EXE extrae solo los nombres permitidos a un directorio temporal aleatorio, ignora opciones externas de Node y lo elimina al salir. Incluye los binarios y el logo del mod, las licencias y el runtime privado verificado de Node.js. LARP, ViceHook, Spotify y los recursos originales del juego se obtienen por separado.

## Desarrollo

`Build.ps1` requiere Visual Studio con herramientas C++ x64, .NET Framework, la copia oficial de Node.js indicada en `third-party/Node-runtime.txt`, el ZIP original v1.1.2 y su fuente estable para compilar el comprobador de audio. Verifica el SHA-256 del ZIP y de Node.js antes de empaquetarlos. El usuario final abre únicamente el EXE. El prototipo todavía está sin firmar y sin publicar.

`Verify.ps1` utiliza copias de los dos recursos necesarios para ensayar instalación, actualización y desinstalación en `mods` y `bin/mods`. La prueba reduce PATH para comprobar que el instalador utiliza su runtime privado. Los originales se leen desde la ruta indicada y las operaciones se limitan a las copias.

En el repositorio de GitHub, descarga el ZIP base v1.1.2 a la carpeta
`vendor/`, o indica su ubicación con el parámetro `-Release`.
El script verifica el SHA-256 antes de usarlo.
