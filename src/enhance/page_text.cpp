// Our pages' texts in the game's language (page_text.h). Host code.
#include <enhance/page_text.h>

#include <runtime/kernel/ee_memory.h>

#include <cstdint>
#include <cstring>

namespace rac3::enhance {

namespace {
constexpr uint32_t kLanguage = 0x00143a07;  // the game's language (languages.md §1): the text's

// {English, French, German, Spanish, Italian}. (rac1): rac1-native-game's text, its accents put back; (game): the game's own word
struct Text {
    const char* t[5];
};
constexpr Text kTexts[] = {
    {{"Audio and Language", "Audio et langue", "Audio und Sprache", "Audio e idioma", "Audio e lingua"}},
    {{"Sound and subtitles", "Son et sous-titres", "Ton und Untertitel", "Sonido y subtítulos", "Suono e sottotitoli"}},
    {{"Adjust sound, languages and subtitles.", "Règle le son, les langues et les sous-titres.", "Ton, Sprache und Untertitel einstellen.", "Ajusta sonido, idiomas y subtítulos.", "Regola audio, lingue e sottotitoli."}},
    {{"Music volume", "Volume musique", "Musiklautstärke", "Volumen de música", "Volume musica"}},
    {{"Effects volume", "Volume effets", "Effektlautstärke", "Volumen de efectos", "Volume effetti"}},
    {{"Quick Select pause", "Pause sélection rapide", "Schnellwahlpause", "Pausa de selección rápida", "Pausa scelta rapida"}},
    {{"Pause while choosing a weapon.", "Mets le jeu en pause pendant le choix.", "Spiel bei der Waffenwahl pausieren.", "Pausa al elegir arma.", "Metti in pausa mentre scegli un'arma."}},
    {{"Help text", "Aide écrite", "Hilfetexte", "Texto de ayuda", "Testi di aiuto"}},
    {{"Spoken help", "Aide vocale", "Sprachhilfe", "Ayuda de voz", "Aiuto vocale"}},
    {{"Show gameplay tips.", "Affiche les conseils.", "Tipps im Spiel anzeigen.", "Muestra consejos de juego.", "Mostra i suggerimenti di gioco."}},
    {{"Play spoken tips.", "Lis les conseils à voix haute.", "Tipps vorlesen.", "Reproduce los consejos de voz.", "Riproduci i suggerimenti vocali."}},
    {{"Horizontal axis", "Axe horizontal", "Horizontale Achse", "Eje horizontal", "Asse orizzontale"}},
    {{"Rotation speed", "Vitesse de rotation", "Drehgeschwindigkeit", "Velocidad de giro", "Velocità rotazione"}},
    {{"Inverted", "Inversé", "Invertiert", "Invertido", "Invertito"}},
    {{"Normal", "Normal", "Normal", "Normal", "Normale"}},
    {{"Pause", "Pause", "Pause", "Pausa", "Pausa"}},
    {{"Main menu", "Menu principal", "Hauptmenü", "Menú principal", "Menu principale"}},
    // Options links, descriptions and button bar
    {{"HD Menus", "Menus HD", "HD-Menüs", "Menús HD", "Menu HD"}},
    {{"Use HD menus, HUD text and button icons.", "Menus, textes du HUD et touches en HD.", "Menüs, HUD-Text und Tasten in HD.",
      "Menús, texto del HUD y botones en HD.", "Menu, testi HUD e icone dei tasti in HD."}},
    {{"Use longer lists in the game menus.", "Utiliser des listes plus longues.", "Längere Menülisten verwenden.",
      "Usar listas más largas en los menús.", "Usa elenchi più lunghi nei menu."}},
    {{"Save", "Sauvegarder", "Speichern", "Guardar", "Salva"}},
    {{"Load", "Charger", "Laden", "Cargar", "Carica"}},
    {{"Audio / Visual", "Audio / Vidéo", "Audio / Video", "Audio / Vídeo", "Audio / Video"}},
    {{"Quit Game", "Quitter le jeu", "Spiel beenden", "Salir del juego", "Abbandona"}},
    {{"Exit to Desktop", "Retour au bureau", "Zum Desktop", "Salir al escritorio", "Esci al desktop"}},
    {{"Close the game?", "Fermer le jeu ?", "Spiel schließen?", "¿Cerrar el juego?", "Chiudere il gioco?"}},
    {{"Unsaved progress will be lost.", "La progression non sauvegardée sera perdue.", "Ungespeicherter Fortschritt geht verloren.", "Se perderá el progreso sin guardar.", "Perderai i progressi non salvati."}},
    {{"Yes", "Oui", "Ja", "Sí", "Sì"}},
    {{"No", "Non", "Nein", "No", "No"}},
    {{"Save progress", "Sauvegarder la partie", "Spielstand sichern", "Guardar progreso", "Salva i progressi"}},
    {{"Open a save", "Charger une partie", "Spielstand öffnen", "Abrir partida", "Apri un salvataggio"}},
    {{"Pad, aim and buttons", "Manette et visée", "Controller und Tasten", "Mando y botones", "Gamepad, mira e tasti"}},
    {{"Original options", "Options d'origine", "Originaloptionen", "Opciones originales", "Opzioni originali"}},
    {{"Window and resolution", "Fenêtre et résolution", "Fenster und Auflösung", "Ventana y resolución", "Finestra e risoluzione"}},
    {{"Quality and detail", "Qualité et détails", "Qualität und Details", "Calidad y detalle", "Qualità e dettagli"}},
    {{"Mix and speakers", "Mixage et enceintes", "Mix und Lautsprecher", "Mezcla y altavoces", "Mix e altoparlanti"}},
    {{"Text and voices", "Texte et voix", "Texte und Stimmen", "Texto y voces", "Testi e voci"}},
    {{"Game options", "Options de jeu", "Spieloptionen", "Opciones de juego", "Opzioni di gioco"}},
    {{"Return to title", "Retour au titre", "Zum Titelbild", "Volver al título", "Torna al titolo"}},
    {{"Save your progress.", "Sauvegarde ta progression.", "Speichere deinen Fortschritt.", "Guarda tu progreso.", "Salva i tuoi progressi."}},
    {{"Continue from a saved game.", "Reprends une partie sauvegardée.", "Lade einen gespeicherten Spielstand.", "Continúa una partida guardada.", "Continua da un salvataggio."}},
    {{"Set up your controller, aim and buttons.", "Configure la manette, la visée et les touches.", "Stelle Controller, Zielmodus und Tasten ein.", "Configura el mando, la puntería y los botones.", "Configura gamepad, mira e tasti."}},
    {{"Open the game's audio and video settings.", "Ouvre les réglages audio et vidéo du jeu.", "Öffne die Ton- und Bildeinstellungen des Spiels.", "Abre los ajustes de audio y vídeo del juego.", "Apri le impostazioni audio e video del gioco."}},
    {{"Choose the window size, resolution and field of view.", "Règle la fenêtre, la résolution et le champ de vision.", "Wähle Fenstergröße, Auflösung und Sichtfeld.", "Elige el tamaño de ventana, la resolución y el campo de visión.", "Scegli dimensioni della finestra, risoluzione e campo visivo."}},
    {{"Adjust lighting, shadows and effects.", "Règle la lumière, les ombres et les effets.", "Passe Beleuchtung, Schatten und Effekte an.", "Ajusta iluminación, sombras y efectos.", "Regola illuminazione, ombre ed effetti."}},
    {{"Choose the audio mix and output channels.", "Choisis le mixage et les canaux de sortie.", "Wähle die Tonmischung und die Ausgabekanäle.", "Elige la mezcla y los canales de salida.", "Scegli il mix audio e i canali di uscita."}},
    {{"Choose the languages for text and speech.", "Choisis la langue du texte et des voix.", "Wähle die Sprache für Text und Sprachausgabe.", "Elige el idioma de los textos y las voces.", "Scegli la lingua dei testi e del doppiaggio."}},
    {{"Set up movies, fades and focus behaviour.", "Règle les vidéos, les fondus et la pause automatique.", "Stelle Videos, Blenden und die automatische Pause ein.", "Configura vídeos, transiciones y pausa automática.", "Regola filmati, dissolvenze e pausa automatica."}},
    {{"Leave the game and return to the title screen.", "Quitte la partie et reviens au menu principal.", "Beende das Spiel und kehre zum Titelbild zurück.", "Sal de la partida y vuelve al título.", "Esci dal gioco e torna alla schermata del titolo."}},
    {{"Back", "Retour", "Zurück", "Volver", "Indietro"}},
    {{"Resume", "Reprendre", "Weiter", "Reanudar", "Riprendi"}},
    {{"Adjust screen", "Régler l'écran", "Bild anpassen", "Ajustar pantalla", "Regola schermo"}},
    {{"Confirm", "Confirmer", "Bestätigen", "Confirmar", "Conferma"}},
    {{"Cancel", "Annuler", "Abbrechen", "Cancelar", "Annulla"}},
    {{"Assign", "Attribuer", "Belegen", "Asignar", "Assegna"}},
    {{"Enable", "Activer", "Einschalten", "Activar", "Attiva"}},
    {{"Disable", "Désactiver", "Ausschalten", "Desactivar", "Disattiva"}},
    {{"Toggle", "Basculer", "Umschalten", "Alternar", "Commuta"}},
    {{"Reset", "Réinitialiser", "Zurücksetzen", "Restablecer", "Ripristina"}},
    // Pause sections and contextual help
    {{"CAMERA", "CAMÉRA", "KAMERA", "CÁMARA", "TELECAMERA"}},
    {{"DISPLAY", "AFFICHAGE", "ANZEIGE", "PANTALLA", "SCHERMO"}},
    {{"GAMEPLAY", "JEU", "SPIEL", "JUEGO", "GIOCO"}},
    {{"LANGUAGE", "LANGUE", "SPRACHE", "IDIOMA", "LINGUA"}},
    {{"Mods", "Mods", "Mods", "Mods", "Mod"}},
    {{"Turn on or off", "Activer ou non", "An oder aus", "Activar o no", "Attive o no"}},
    {{"Choose the mods to play with.", "Choisis les mods de ta partie.", "Wähle die Mods, mit denen du spielst.", "Elige los mods de tu partida.", "Scegli le mod con cui giocare."}},
    {{"More mods", "Autres mods", "Weitere Mods", "Más mods", "Altre mod"}},
    {{"Show the next mods.", "Affiche les mods suivants.", "Zeigt die nächsten Mods.", "Muestra los mods siguientes.", "Mostra le mod successive."}},
    {{"Style", "Style", "Stil", "Estilo", "Stile"}},
    {{"Buttons", "Touches", "Tasten", "Botones", "Tasti"}},
    {{"Feedback", "Vibrations", "Vibration", "Vibración", "Vibrazione"}},
    {{"Camera mode", "Mode caméra", "Kameramodus", "Modo cámara", "Mod. telecamera"}},
    {{"3rd", "3ème pers.", "3. Person", "3a pers.", "3a pers."}},
    {{"Lock-Strafe", "Déplacement latéral", "Seitwärtsmodus", "Bloqueo lateral", "Blocco spostamento"}},
    {{"Strafe", "Dépl. lat.", "Seitw.", "Bloqueo", "Blocco"}},
    {{"1st", "1ère pers.", "1. Person", "1a pers.", "1a pers."}},
    {{"Text", "Texte", "Text", "Texto", "Testo"}},
    {{"Device to configure", "Périphérique à configurer", "Gerät für die Belegung wählen", "Dispositivo para configurar", "Dispositivo da configurare"}},
    {{"Choose the controller", "Choisir la manette", "Controller wählen", "Elegir el mando", "Scegli il controller"}},
    {{"Cross, then press a button on the pad", "Croix, puis un bouton de la manette", "Kreuz, dann Taste am Controller", "Equis y un botón del mando", "Croce, poi un tasto sul controller"}},
    {{"AUTO: every connected pad", "AUTO : toutes les manettes", "AUTO: alle Controller", "AUTO: todos los mandos", "AUTO: tutti i controller"}},
    {{"Change the buttons", "Modifier les touches", "Tasten ändern", "Cambiar los botones", "Cambia i tasti"}},
    {{"Output mode", "Mono ou stéréo", "Mono oder Stereo", "Mono o estéreo", "Mono o stereo"}},
    {{"Menus and subtitles", "Menus et sous-titres", "Menüs und Untertitel", "Menús y subtítulos", "Menu e sottotitoli"}},
    {{"Subtitles in the movies", "Sous-titres des vidéos", "Untertitel in den Filmen", "Subtítulos de los vídeos", "Sottotitoli dei filmati"}},
    {{"The PAL version's texts", "Textes de la version PAL", "Texte der PAL-Version", "Textos de la versión PAL", "Testi della versione PAL"}},
    {{"Style and aim", "Style et visée", "Stil und Zielen", "Estilo y puntería", "Stile e mira"}},
    {{"Press X to assign", "Appuie sur X pour attribuer", "Mit X neu belegen", "Pulsa X para asignar", "Premi X per assegnare"}},
    {{"Reset device", "Rétablir les touches", "Standardbelegung laden", "Restaurar botones", "Ripristina i comandi"}},
    {{"Mouse settings", "Régler la vue à la souris", "Kamera mit der Maus steuern", "Ajustar vista con ratón", "Regola la visuale col mouse"}},
    {{"Use the mouse in the menus", "Utiliser la souris dans les menus", "Menüs mit der Maus bedienen", "Usar el ratón en los menús", "Usa il mouse nei menu"}},
    {{"Mouse input", "Direct ou via le joystick", "Direkt oder Stick simulieren", "Directo o con joystick", "Diretto o tramite levetta"}},
    {{"Mouse speed while aiming in Modern", "Vitesse de la souris en visée (Moderne)", "Maustempo beim Zielen (Modern)", "Velocidad del ratón al apuntar (Moderno)", "Velocità del mouse mentre miri (Moderna)"}},
    {{"Mouse speed", "Vitesse de la souris", "Mausgeschwindigkeit", "Velocidad del ratón", "Velocità del mouse"}},
    {{"Vertical axis", "Axe vertical", "Vertikale Achse", "Eje vertical", "Asse verticale"}},
    {{"Pad effects", "Vibration de la manette", "Controller-Vibration", "Vibración del mando", "Vibrazione del controller"}},
    {{"Restart to apply", "Redémarrer pour appliquer", "Neustart erforderlich", "Reinicia para aplicar", "Riavvia per applicare"}},
    {{"Picture effects", "Active les effets avancés", "Grafikeffekte aktivieren", "Activar efectos avanzados", "Attiva gli effetti avanzati"}},
    {{"Audio mix", "Précision du mixage", "Genauigkeit der Mischung", "Precisión de la mezcla", "Precisione del mix"}},
    {{"Output channels", "Canaux de sortie", "Ausgabekanäle", "Canales de salida", "Canali di uscita"}},
    {{"On return to title", "Au retour au menu principal", "Ab Rückkehr ins Hauptmenü", "Al volver al menú principal", "Al ritorno al menu principale"}},
    {{"Voice language", "Langue des voix", "Sprachausgabe", "Idioma de las voces", "Lingua del doppiaggio"}},
    {{"Inactive window", "Pause en arrière-plan", "Pause im Hintergrund", "Pausa en segundo plano", "Pausa in secondo piano"}},
    {{"Opening movies", "Vidéos de démarrage", "Startvideos abspielen", "Vídeos de inicio", "Filmati di avvio"}},
    {{"Short press: a recent item", "Appui court : un objet récent", "Kurz drücken: letztes Objekt", "Toque corto: un objeto reciente", "Tocco breve: un oggetto recente"}},
    {{"Prototype robot on next level load", "Robot prototype au prochain chargement", "Prototyp ab dem nächsten Level", "Prototipo al cargar el próximo nivel", "Prototipo dal prossimo livello"}},
    {{"Transition speed", "Vitesse des transitions", "Tempo der Übergänge", "Velocidad de transición", "Velocità delle transizioni"}},

    {{"Enable Enhanced for more", "Active Amélioré pour régler", "Mehr Optionen mit Verbessert", "Activa Mejorado para ajustar", "Attiva Migliorata per regolare"}},
    {{"Change style", "Changer de style", "Stil wechseln", "Cambiar estilo", "Cambia stile"}},
    {{"Axes and rotation speed", "Axes et vitesse de rotation", "Achsen und Drehgeschwindigkeit", "Ejes y velocidad de giro", "Assi e velocità di rotazione"}},
    {{"Controls / Camera", "Commandes / Caméra", "Steuerung / Kamera", "Controles / Cámara", "Controlli / Telecamera"}},
    {{"Triggers", "Gâchettes", "Trigger", "Gatillos", "Grilletti"}},
    {{"Modern + DualSense", "Moderne + DualSense", "Modern + DualSense", "Moderno + DualSense", "Moderna + DualSense"}},
    {{"Window or full screen", "Fenêtre ou plein écran", "Fenster oder Vollbild", "Ventana o pantalla completa", "Finestra o schermo intero"}},
    {{"Full-screen monitor", "Écran du mode plein écran", "Monitor für Vollbild", "Monitor de pantalla completa", "Monitor a schermo intero"}},
    {{"Size in windowed mode", "Dimensions de la fenêtre", "Größe im Fenstermodus", "Tamaño de la ventana", "Dimensioni della finestra"}},
    {{"Sync to the monitor", "Synchroniser avec l'écran", "Mit Monitor synchronisieren", "Sincronizar con la pantalla", "Sincronizza col monitor"}},
    {{"Maximum frames per second", "Images par seconde au maximum", "Maximale Bilder pro Sekunde", "Máximo de imágenes por segundo", "Limite fotogrammi al secondo"}},
    {{"3D resolution only", "Résolution de la 3D seule", "Nur die 3D-Auflösung", "Solo resolución 3D", "Solo risoluzione 3D"}},
    {{"Width of the game view", "Largeur de la vue du jeu", "Breite des Spielbildes", "Anchura de la vista del juego", "Larghezza della visuale"}},
    {{"Black bars or stretch", "Bandes noires ou étirement", "Balken oder Streckung", "Barras negras o estirar", "Bande nere o estensione"}},
    {{"Counter placement", "Position des compteurs", "Position der Anzeigen", "Posición de contadores", "Posizione dei contatori"}},
    {{"Camera viewing angle", "Angle de la caméra", "Blickwinkel der Kamera", "Ángulo de visión", "Angolo di visuale"}},
    {{"Detail of distant objects", "Détail des objets éloignés", "Details entfernter Objekte", "Detalle de objetos lejanos", "Dettaglio oggetti lontani"}},
    {{"Texture resolution", "Résolution des textures", "Texturauflösung", "Resolución de texturas", "Risoluzione texture"}},
    {{"Smooth edges, sharp HUD", "Bords lissés, HUD net", "Glatte Kanten, scharfes HUD", "Bordes suaves, HUD nítido", "Bordi morbidi, HUD nitido"}},
    {{"Apply a group of settings", "Appliquer un profil", "Grafikprofil anwenden", "Aplicar un perfil", "Applica un profilo grafico"}},
    {{"Scene lighting quality", "Qualité de l'éclairage", "Qualität der Beleuchtung", "Calidad de iluminación", "Qualità illuminazione"}},
    {{"Darkness of shadows", "Intensité des ombres", "Dunkelheit der Schatten", "Intensidad de sombras", "Intensità delle ombre"}},
    {{"Shadow range", "Portée des ombres", "Schattenreichweite", "Alcance de sombras", "Distanza delle ombre"}},
    {{"Moving shadows", "Ombres mobiles", "Bewegliche Schatten", "Sombras en movimiento", "Ombre in movimento"}},
    {{"Extra light sources", "Éclairages supplémentaires", "Weitere Lichtquellen", "Luces adicionales", "Luci aggiuntive"}},
    {{"Shading in corners", "Ombres dans les angles", "Schatten in Ecken", "Sombras en esquinas", "Ombre negli angoli"}},
    {{"Depth of contact shadows", "Densité des ombres de contact", "Stärke der Kontaktschatten", "Sombras de contacto", "Intensità ombre di contatto"}},
    {{"Sunbeam quality", "Qualité des rayons", "Qualität der Sonnenstrahlen", "Calidad de rayos solares", "Qualità raggi solari"}},
    {{"Airborne particles", "Particules en suspension", "Partikel in der Luft", "Partículas en el aire", "Particelle in sospensione"}},
    {{"Metal, wet floors, lava", "Métal, sols mouillés, lave", "Metall, nasse Böden, Lava", "Metal, suelos mojados, lava", "Metallo, suoli bagnati, lava"}},
    {{"Smooth light on models", "Lumière douce sur les modèles", "Weiches Licht auf Modellen", "Luz suave en los modelos", "Luce morbida sui modelli"}},
    // the pages (their Options entries and titles)
    {{"GRAPHICS", "GRAPHISMES", "GRAFIK", "GRÁFICOS", "GRAFICA"}},  // (rac1)
    {{"Confirm reset", "Confirmer la réinitialisation", "Zurücksetzen bestätigen", "Confirmar reinicio", "Conferma ripristino"}},
    {{"Open", "Ouvrir", "Öffnen", "Abrir", "Apri"}},
    {{"Select", "Choisir", "Wählen", "Elegir", "Scegli"}},
    {{"Change", "Modifier", "Ändern", "Cambiar", "Cambia"}},
    {{"OPTIONS", "OPTIONS", "OPTIONEN", "OPCIONES", "OPZIONI"}},
    {{"CONTROLS", "COMMANDES", "STEUERUNG", "CONTROLES", "CONTROLLI"}},  // (rac1; French the game's COMMANDES / CAMÉRA)
    {{"ADVANCED", "AVANCÉ", "ERWEITERT", "AVANZADO", "AVANZATE"}},  // (rac1)
    {{"SOUND", "SON", "AUDIO", "SONIDO", "AUDIO"}},  // (game: 0x146)

    // Options > Display, as in RAC2
    {{"World Renderer", "Rendu du décor", "Weltdarstellung", "Dibujo del mundo", "Disegno del mondo"}},
    {{"Classic", "Classique", "Klassisch", "Clásico", "Classico"}},
    {{"Native", "Natif", "Nativ", "Nativo", "Nativo"}},
    {{"Choose how the levels are drawn.", "Choisit le rendu des niveaux.", "Wie die Level gezeichnet werden.",
      "Cómo se dibujan los niveles.", "Come vengono disegnati i livelli."}},
    // Graphics: the rows
    {{"Renderer", "Moteur de rendu", "Renderer", "Renderizador", "Renderer"}},  // (M23: rac1's; French ours)
    {{"GPU", "GPU", "GPU", "GPU", "GPU"}},  // (rac1)
    {{"Display", "Affichage", "Anzeigemodus", "Modo de pantalla", "Modalità schermo"}},  // (rac1's Display Mode)
    {{"Monitor", "Moniteur", "Bildschirm", "Monitor", "Monitor"}},  // (rac1)
    {{"Window Size", "Taille de fenêtre", "Fenstergröße", "Tamaño de ventana", "Finestra"}},  // (rac1)
    {{"V-Sync", "V-Sync", "V-Sync", "V-Sync", "V-Sync"}},
    {{"Game Speed", "Vitesse du jeu", "Spieltempo", "Velocidad del juego", "Velocità di gioco"}},  // (rac1)
    {{"Slower in play, not in menus", "Ralentit le jeu, pas les menus", "Nur im Spiel, nicht in Menüs", "Más lento al jugar, no en menús", "Rallenta il gioco, non i menu"}},
    {{"Frame Rate Cap", "Limite FPS", "Bildratenlimit", "Límite de FPS", "Limite FPS"}},  // (rac1)
    {{"Render Resolution", "Résolution 3D", "Renderauflösung", "Resolución 3D", "Risoluzione 3D"}},  // (rac1)
    {{"Aspect Ratio", "Format d'image", "Seitenverhältnis", "Relación de aspecto", "Formato"}},  // (rac1)
    {{"Fit to Screen", "Ajustement", "Bildanpassung", "Ajuste", "Adattamento"}},  // (rac1)
    {{"HUD", "HUD", "HUD", "HUD", "HUD"}},
    {{"Field of View", "Champ de vision", "Sichtfeld", "Campo de visión", "Campo visivo"}},  // (rac1)
    {{"Level of Detail", "Niveau de détail", "Detailstufe", "Nivel de detalle", "Livello di dettaglio"}},  // (rac1)
    {{"Texture Detail", "Détail des textures", "Texturdetail", "Detalle de texturas", "Dettaglio texture"}},  // (rac1)
    {{"Anti-Aliasing", "Anticrénelage", "Kantenglättung", "Antialiasing", "Antialiasing"}},  // (rac1)
    {{"Graphics", "Graphismes", "Grafik", "Gráficos", "Grafica"}},  // (rac1)
    {{"Preset", "Préréglage", "Voreinstellung", "Preajuste", "Preset"}},  // (rac1)
    {{"Lighting", "Éclairage", "Beleuchtung", "Iluminación", "Illuminazione"}},  // (rac1)
    {{"Shadow Strength", "Intensité des ombres", "Schattenstärke", "Intensidad de sombras", "Intensità ombre"}},  // (rac1)
    {{"Shadow Distance", "Distance des ombres", "Schattendistanz", "Distancia de sombras", "Distanza ombre"}},  // (rac1)
    {{"Dynamic Shadows", "Ombres dynamiques", "Dynamische Schatten", "Sombras dinámicas", "Ombre dinamiche"}},  // (rac1)
    {{"Secondary Lights", "Lumières secondaires", "Zusatzlichter", "Luces secundarias", "Luci secondarie"}},  // (rac1)
    {{"Ambient Occlusion", "Occlusion ambiante", "Umgebungsverdeckung", "Oclusión ambiental", "Occlusione ambientale"}},  // (rac1)
    {{"AO Intensity", "Intensité occlusion", "Verdeckungsstärke", "Intensidad de oclusión", "Intensità occlusione"}},  // (rac1)
    {{"Sun Rays", "Rayons du soleil", "Sonnenstrahlen", "Rayos de sol", "Raggi di sole"}},  // (rac1)
    {{"Ambient Particles", "Particules ambiantes", "Umgebungspartikel", "Partículas ambientales", "Particelle ambientali"}},  // (rac1)
    {{"Surface Detail", "Détail des surfaces", "Oberflächendetail", "Detalle de superficies", "Dettaglio superfici"}},  // (rac1)
    {{"Per-Pixel Lighting", "Lumière par pixel", "Licht pro Pixel", "Luz por píxel", "Luce per pixel"}},  // (rac1)
    // Graphics: the values
    {{"Window", "Fenêtre", "Fenster", "Ventana", "Finestra"}},  // (rac1)
    {{"Fullscreen", "Plein écran", "Vollbild", "Completa", "Intero"}},  // (rac1)
    {{"Primary", "Principal", "Primär", "Principal", "Principale"}},
    {{"Unlimited", "Illimité", "Unbegrenzt", "Sin límite", "Illimitato"}},  // (rac1)
    {{"Original", "Original", "Original", "Original", "Originale"}},  // (rac1)
    {{"4:3 Original", "4:3 Original", "4:3 Original", "4:3 Original", "4:3 Originale"}},  // (rac1)
    {{"Fill Screen", "Remplir", "Füllen", "Llenar", "Riempi"}},  // (rac1)
    {{"Black Bars", "Bandes noires", "Balken", "Bandas", "Bande nere"}},  // (rac1)
    {{"Stretch", "Étirer", "Strecken", "Estirar", "Stira"}},  // (rac1)
    {{"Fit Screen", "Toute la largeur", "Ganze Breite", "Todo el ancho", "Tutta la larghezza"}},  // (rac1)
    {{"Low", "Bas", "Niedrig", "Bajo", "Basso"}},  // (rac1)
    {{"Medium", "Moyen", "Mittel", "Medio", "Medio"}},  // (rac1)
    {{"High", "Élevé", "Hoch", "Alto", "Alto"}},  // (rac1)
    {{"Maximum", "Maximum", "Maximum", "Máximo", "Massimo"}},  // (rac1)
    {{"Full", "Complet", "Voll", "Completo", "Pieno"}},  // (rac1)
    {{"Enhanced", "Amélioré", "Verbessert", "Mejorado", "Migliorata"}},  // (rac1)
    {{"Custom", "Personnalisé", "Eigene", "Personal", "Personale"}},  // (rac1)
    {{"Game's", "Du jeu", "Des Spiels", "Del juego", "Del gioco"}},  // (rac1)
    {{"All", "Toutes", "Alle", "Todas", "Tutte"}},  // (rac1)
    {{"Automatic", "Automatique", "Automatisch", "Automática", "Automatica"}},  // (rac1)
    {{"Not with OpenGL", "Pas avec OpenGL", "Nicht mit OpenGL", "No con OpenGL", "Non con OpenGL"}},
    {{"No Sun", "Sans soleil", "Ohne Sonne", "Sin sol", "Senza sole"}},
    {{"On", "Oui", "Ein", "Sí", "Sì"}},   // (game: 0x175)
    {{"Off", "Non", "Aus", "No", "No"}},  // (game: 0x176)

    // Controls
    {{"Device", "Périphérique", "Gerät", "Dispositivo", "Dispositivo"}},  // (rac1)
    {{"Gamepad", "Manette", "Gamepad", "Mando", "Gamepad"}},  // (rac1)
    {{"Keyboard / Mouse", "Clavier / Souris", "Tastatur / Maus", "Teclado / Ratón", "Tastiera / Mouse"}},  // (rac1)
    {{"Controller", "Manette", "Controller", "Mando", "Controller"}},  // (2026-12-15: which gamepad, rac-engine pad-choose.md)
    {{"Missing", "Absente", "Fehlt", "Ausente", "Assente"}},
    {{"not connected", "non connectée", "nicht verbunden", "no conectado", "non collegato"}},
    {{"From", "De", "Von", "De", "Da"}},
    {{"Cross", "Croix", "Kreuz", "Equis", "Croce"}},  // (rac1)
    {{"Circle", "Rond", "Kreis", "Círculo", "Cerchio"}},  // (rac1)
    {{"Square", "Carré", "Quadrat", "Cuadrado", "Quadrato"}},  // (rac1)
    {{"Triangle", "Triangle", "Dreieck", "Triángulo", "Triangolo"}},  // (rac1)
    {{"D-pad", "Croix dir.", "Steuerkreuz", "Cruceta", "Croce direz."}},  // (rac1)
    {{"Left Stick", "Joystick gauche", "Linker Stick", "Stick izquierdo", "Levetta sinistra"}},  // (rac1)
    {{"Right Stick", "Joystick droit", "Rechter Stick", "Stick derecho", "Levetta destra"}},  // (rac1)
    {{"Invert Look (Y)", "Inverser la vue (Y)", "Blick umkehren (Y)", "Invertir vista (Y)", "Inverti visuale (Y)"}},  // (rac1)
    {{"Gamepad Defaults", "Manette par défaut", "Gamepad-Standard", "Mando por defecto", "Gamepad predefinito"}},
    {{"Keyboard / Mouse Defaults", "Clavier / Souris par défaut", "Tastatur / Maus Standard", "Teclado / Ratón por defecto",
      "Tastiera / Mouse predefiniti"}},
    {{"Press a button", "Appuyez sur un bouton", "Taste drücken", "Pulsa un botón", "Premi un tasto"}},  // (rac1)
    {{"Press a key", "Appuyez sur une touche", "Taste drücken", "Pulsa una tecla", "Premi un tasto"}},  // (rac1)
    {{"Press Up", "Touche haut", "Taste oben", "Tecla arriba", "Tasto su"}},  // (rac1's up, down, left, right)
    {{"Press Down", "Touche bas", "Taste unten", "Tecla abajo", "Tasto giù"}},
    {{"Press Left", "Touche gauche", "Taste links", "Tecla izquierda", "Tasto sinistra"}},
    {{"Press Right", "Touche droite", "Taste rechts", "Tecla derecha", "Tasto destra"}},
    {{"Mouse", "Souris", "Maus", "Ratón", "Mouse"}},
    {{"Arrow Keys", "Flèches", "Pfeiltasten", "Flechas", "Frecce"}},
    {{"Left Click", "Clic gauche", "Linksklick", "Clic izquierdo", "Clic sinistro"}},
    {{"Right Click", "Clic droit", "Rechtsklick", "Clic derecho", "Clic destro"}},
    {{"Middle Click", "Clic milieu", "Mittelklick", "Clic central", "Clic centrale"}},
    // (M21) the weapon actions, the mouse, the vibration
    {{"Next Weapon", "Arme suivante", "Nächste Waffe", "Arma siguiente", "Arma successiva"}},  // (rac1)
    {{"Previous Weapon", "Arme précédente", "Vorherige Waffe", "Arma anterior", "Arma precedente"}},  // (rac1)
    {{"Wheel Up", "Molette haut", "Mausrad hoch", "Rueda arriba", "Rotella su"}},
    {{"Wheel Down", "Molette bas", "Mausrad runter", "Rueda abajo", "Rotella giù"}},
    {{"Mouse Look", "Vue à la souris", "Maussteuerung", "Vista con ratón", "Visuale col mouse"}},
    {{"Mouse in Menus", "Souris dans les menus", "Maus in Menüs", "Ratón en menús", "Mouse nei menu"}},
    {{"Mouse Mode", "Mode souris", "Mausmodus", "Modo del ratón", "Modo mouse"}},  // (M22; rac1)
    {{"Direct", "Direct", "Direkt", "Directo", "Diretto"}},  // (rac1)
    {{"Stick", "Joystick", "Stick", "Stick", "Levetta"}},  // (rac1; French as the Right Stick row's)
    {{"Mouse Sensitivity", "Sensibilité souris", "Mausempfindlichkeit", "Sensibilidad del ratón", "Sensibilità mouse"}},  // (rac1)
    {{"Aim Sensitivity", "Sensibilité de visée", "Zielempfindlichkeit", "Sensibilidad al apuntar", "Sensibilità mira"}},
    {{"Vibration Strength", "Force des vibrations", "Vibrationsstärke", "Intensidad de vibración", "Intensità vibrazione"}},
    // (the Modern control style; "Modern" and the triggers' name rac1's)
    {{"Control Style", "Style de commandes", "Steuerungsstil", "Estilo de control", "Stile di controllo"}},
    {{"Third Person", "Troisième personne", "Third-Person", "Tercera persona", "Terza persona"}},
    {{"Modern", "Moderne", "Modern", "Moderno", "Moderno"}},
    {{"MODERN", "MODERNE", "MODERN", "MODERNO", "MODERNA"}},
    {{"MODERN MODE", "MODE MODERNE", "MODERNER MODUS", "MODO MODERNO", "STILE MODERNO"}},  // (the game's Camera Mode row)
    {{"Aim", "Viser", "Zielen", "Apuntar", "Mira"}},  // (its pad picture)
    {{"Aim View", "Vue de visée", "Zielansicht", "Vista de apuntado", "Visuale di mira"}},
    {{"Shoulder", "Épaule", "Schulter", "Hombro", "Spalla"}},
    {{"SHOULDER", "ÉPAULE", "SCHULTER", "HOMBRO", "IN SPALLA"}},
    {{"Centred", "Centrée", "Zentriert", "Centrada", "Centrata"}},
    {{"Aim Distance", "Distance de visée", "Zielabstand", "Distancia de apuntado", "Distanza di mira"}},
    {{"Aim Side Offset", "Décalage de visée", "Seitenversatz", "Desvío lateral", "Scarto laterale"}},
    {{"Aim Height", "Hauteur de visée", "Zielhöhe", "Altura de apuntado", "Altezza di mira"}},
    {{"Trigger Fire", "Tir à la gâchette", "Feuern mit Trigger", "Disparo con gatillo", "Fuoco col grilletto"}},
    {{"Aim in Fixed Cameras", "Visée en caméra fixe", "Zielen bei fester Kamera", "Apuntar con cámara fija", "Mira con camera fissa"}},
    {{"Adaptive Triggers", "Gâchettes adaptatives", "Adaptive Trigger", "Gatillos adaptativos", "Grilletti adattivi"}},
    {{"DualSense only", "DualSense seul", "Nur DualSense", "Solo DualSense", "Solo DualSense"}},

    // Advanced
    {{"Subtitles", "Sous-titres", "Untertitel", "Subtítulos", "Sottotitoli"}},  // (game: 0x148)
    {{"Voice", "Voix", "Stimme", "Voz", "Voce"}},  // (game: 0x18d)
    {{"Tap Triangle", "Appui Triangle", "Dreieck kurz", "Toque Triángulo", "Tocco Triangolo"}},  // (rac1)
    {{"Pause on Focus Loss", "Pause si inactif", "Pause ohne Fokus", "Pausa sin foco", "Pausa senza focus"}},
    {{"Intro Movies", "Vidéos d'intro", "Intro-Filme", "Vídeos de intro", "Filmati iniziali"}},
    {{"Fades", "Fondus", "Blenden", "Fundidos", "Dissolvenze"}},  // (rac1)
    {{"First Agents", "Premiers agents", "Erste Agenten", "Primeros agentes", "Primi agenti"}},  // (the Agents of Doom)
    {{"Corrected Texts", "Textes corrigés", "Korrigierte Texte", "Textos corregidos", "Testi corretti"}},
    {{"Fix: Comic Objects", "Corr. objets des BD", "Fix: Comic-Objekte", "Corr.: objetos cómic", "Corr.: oggetti fumetti"}},
    {{"Qwark's carried objects stay visible.", "Les objets portés par Qwark restent visibles.", "Von Qwark getragene Objekte bleiben sichtbar.",
      "Los objetos que lleva Qwark siguen visibles.", "Gli oggetti portati da Qwark restano visibili."}},
    {{"Skip", "Passer", "Überspringen", "Saltar", "Salta"}},
    {{"Fast", "Rapides", "Schnell", "Rápidos", "Rapide"}},  // (rac1)
    {{"Same as Text", "Comme le texte", "Wie der Text", "Como el texto", "Come il testo"}},  // (rac1)
    {{"English", "Anglais", "Englisch", "Inglés", "Inglese"}},  // (rac1)
    {{"French", "Français", "Französisch", "Francés", "Francese"}},  // (rac1)
    {{"German", "Allemand", "Deutsch", "Alemán", "Tedesco"}},  // (rac1)
    {{"Spanish", "Espagnol", "Spanisch", "Español", "Spagnolo"}},  // (rac1)
    {{"Italian", "Italien", "Italienisch", "Italiano", "Italiano"}},  // (rac1)

    // Sound (M20)
    {{"Sound", "Son", "Audio", "Sonido", "Audio"}},  // (game: 0x146)
    {{"Mono", "Mono", "Mono", "Mono", "Mono"}},  // (game: 0x236)
    {{"Stereo", "Stéréo", "Stereo", "Estéreo", "Stereo"}},  // (game: 0x237)
    {{"Mix", "Mixage", "Mischung", "Mezcla", "Mix"}},  // (rac1)
    {{"High Precision", "Haute précision", "Hohe Präzision", "Alta precisión", "Alta precisione"}},  // (rac1)
    // Skins (docs/skins.md)
    {{"Ratchet's Skin", "Apparence de Ratchet", "Ratchets Skin", "Aspecto de Ratchet", "Aspetto di Ratchet"}},
    {{"The look Ratchet wears.", "L'apparence que porte Ratchet.", "Das Aussehen von Ratchet.", "El aspecto que lleva Ratchet.", "L'aspetto che indossa Ratchet."}},
    {{"Speakers", "Enceintes", "Lautsprecher", "Altavoces", "Altoparlanti"}},
};

// the table's column of a game language code (0 English, 2 French, 3 German, 4 Spanish, 5 Italian), 0 for any other
int column(int lang) { return lang >= 2 && lang <= 5 ? lang - 1 : 0; }
}  // namespace

std::string page_text_in(const std::string& english, int lang) {
    const int c = column(lang);
    if (c == 0) return english;
    for (const Text& t : kTexts)
        if (english == t.t[0]) return t.t[c];
    return english;
}

std::string page_text(const std::string& english) { return page_text_in(english, ee_read<uint8_t>(kLanguage)); }

}  // namespace rac3::enhance
