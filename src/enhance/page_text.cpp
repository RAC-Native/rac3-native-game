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
    // the pages (their Options entries and titles)
    {{"GRAPHICS", "GRAPHISMES", "GRAFIK", "GRÁFICOS", "GRAFICA"}},  // (rac1)
    {{"CONTROLS", "COMMANDES", "STEUERUNG", "CONTROLES", "CONTROLLI"}},  // (rac1; French the game's COMMANDES / CAMÉRA)
    {{"ADVANCED", "AVANCÉ", "ERWEITERT", "AVANZADO", "AVANZATE"}},  // (rac1)
    {{"SOUND", "SON", "AUDIO", "SONIDO", "AUDIO"}},  // (game: 0x146)

    // Graphics: the rows
    {{"Renderer", "Moteur de rendu", "Renderer", "Renderizador", "Renderer"}},  // (M23: rac1's; French ours)
    {{"Display", "Affichage", "Anzeigemodus", "Modo de pantalla", "Modalità schermo"}},  // (rac1's Display Mode)
    {{"Monitor", "Moniteur", "Bildschirm", "Monitor", "Monitor"}},  // (rac1)
    {{"Window Size", "Taille de fenêtre", "Fenstergröße", "Tamaño de ventana", "Finestra"}},  // (rac1)
    {{"V-Sync", "V-Sync", "V-Sync", "V-Sync", "V-Sync"}},
    {{"Frame Rate Cap", "Limite FPS", "Bildratenlimit", "Límite de FPS", "Limite FPS"}},  // (rac1)
    {{"Render Resolution", "Résolution 3D", "Renderauflösung", "Resolución 3D", "Risoluzione 3D"}},  // (rac1)
    {{"Aspect Ratio", "Format d'image", "Seitenverhältnis", "Relación de aspecto", "Formato"}},  // (rac1)
    {{"Fit to Screen", "Ajustement", "Bildanpassung", "Ajuste", "Adattamento"}},  // (rac1)
    {{"HUD", "HUD", "HUD", "HUD", "HUD"}},
    {{"Field of View", "Champ de vision", "Sichtfeld", "Campo de visión", "Campo visivo"}},  // (rac1)
    {{"Level of Detail", "Niveau de détail", "Detailstufe", "Nivel de detalle", "Livello di dettaglio"}},  // (rac1)
    {{"Texture Detail", "Détail des textures", "Texturdetail", "Detalle de texturas", "Dettaglio texture"}},  // (rac1)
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
    {{"No Sun", "Sans soleil", "Ohne Sonne", "Sin sol", "Senza sole"}},
    {{"On", "Oui", "Ein", "Sí", "Sì"}},   // (game: 0x175)
    {{"Off", "Non", "Aus", "No", "No"}},  // (game: 0x176)

    // Controls
    {{"Device", "Périphérique", "Gerät", "Dispositivo", "Dispositivo"}},  // (rac1)
    {{"Gamepad", "Manette", "Gamepad", "Mando", "Gamepad"}},  // (rac1)
    {{"Keyboard / Mouse", "Clavier / Souris", "Tastatur / Maus", "Teclado / Ratón", "Tastiera / Mouse"}},  // (rac1)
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
    {{"Mouse Mode", "Mode souris", "Mausmodus", "Modo del ratón", "Modo mouse"}},  // (M22; rac1)
    {{"Direct", "Direct", "Direkt", "Directo", "Diretto"}},  // (rac1)
    {{"Stick", "Joystick", "Stick", "Stick", "Levetta"}},  // (rac1; French as the Right Stick row's)
    {{"Mouse Sensitivity", "Sensibilité souris", "Mausempfindlichkeit", "Sensibilidad del ratón", "Sensibilità mouse"}},  // (rac1)
    {{"Vibration Strength", "Force des vibrations", "Vibrationsstärke", "Intensidad de vibración", "Intensità vibrazione"}},
    // (the Modern control style; "Modern" and the triggers' name rac1's)
    {{"Control Style", "Style de commandes", "Steuerungsstil", "Estilo de control", "Stile di controllo"}},
    {{"Third Person", "Troisième personne", "Third-Person", "Tercera persona", "Terza persona"}},
    {{"Modern", "Moderne", "Modern", "Moderno", "Moderno"}},
    {{"MODERN MODE", "MODE MODERNE", "MODERNER MODUS", "MODO MODERNO", "STILE MODERNO"}},  // (the game's Camera Mode row)
    {{"Aim", "Viser", "Zielen", "Apuntar", "Mira"}},  // (its pad picture)
    {{"Aim View", "Vue de visée", "Zielansicht", "Vista de apuntado", "Visuale di mira"}},
    {{"Shoulder", "Épaule", "Schulter", "Hombro", "Spalla"}},
    {{"Centred", "Centrée", "Zentriert", "Centrada", "Centrata"}},
    {{"Aim Distance", "Distance de visée", "Zielabstand", "Distancia de apuntado", "Distanza di mira"}},
    {{"Aim Side Offset", "Décalage de visée", "Seitenversatz", "Desvío lateral", "Scarto laterale"}},
    {{"Trigger Fire", "Tir à la gâchette", "Feuern mit Trigger", "Disparo con gatillo", "Fuoco col grilletto"}},
    {{"Aim in Fixed Cameras", "Visée en caméra fixe", "Zielen bei fester Kamera", "Apuntar con cámara fija", "Mira con camera fissa"}},
    {{"Adaptive Triggers", "Gâchettes adaptatives", "Adaptive Trigger", "Gatillos adaptativos", "Grilletti adattivi"}},
    {{"DualSense only", "DualSense seul", "Nur DualSense", "Solo DualSense", "Solo DualSense"}},

    // Advanced
    {{"Subtitles", "Sous-titres", "Untertitel", "Subtítulos", "Sottotitoli"}},  // (game: 0x148)
    {{"Voice", "Voix", "Stimme", "Voz", "Voce"}},  // (game: 0x18d)
    {{"Pause on Focus Loss", "Pause si inactif", "Pause ohne Fokus", "Pausa sin foco", "Pausa senza focus"}},
    {{"Intro Movies", "Vidéos d'intro", "Intro-Filme", "Vídeos de intro", "Filmati iniziali"}},
    {{"Fades", "Fondus", "Blenden", "Fundidos", "Dissolvenze"}},  // (rac1)
    {{"Corrected Texts", "Textes corrigés", "Korrigierte Texte", "Textos corregidos", "Testi corretti"}},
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
