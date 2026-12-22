/* Tuner 110 — Application State, Built-in EN/KO Locales, Strobe Canvas Renderer & Native Bridge */
(function () {
  'use strict';

  const {
    BASIC_PRESETS,
    PRO_INSTRUMENTS,
    STD_EN_NOTES,
    NOTE_SYSTEMS,
    TRANSPOSE_SEMI,
    DIATONIC_MAJOR_PCS,
    CANONICAL_EXT_QUEUES,
    decodeNotationCode,
    encodeNotationCode,
    getDefaultCustomSeeds,
    getBasicGearVectorSVG,
    getBasicInstStencilSVG,
    mkStrings
  } = window.TUNER110_PRESETS;

  const rootEl = document.documentElement;
  window.addEventListener('pointerdown', (e) => {
    rootEl.dataset.inputTouch = (e.pointerType === 'touch') ? 'true' : 'false';
    rootEl.dataset.kbNav = 'false';
  }, { passive: true });
  window.addEventListener('keydown', (e) => {
    if (e.key === 'Tab' || e.key.startsWith('Arrow')) rootEl.dataset.kbNav = 'true';
  }, { passive: true });

  // ==========================================================================
  // 1. Built-in Localization Dictionary (EN Default + KO) & External Pack Hook
  //    Future 72-language pack (locales/tuner_locales.js) registers via
  //    window.registerTuner110Locales({ locales: { ... } }) or window.TUNER110_EXTRA_LOCALES.
  // ==========================================================================
  const LOCALES = {
    en: {
      btnChromatic: 'Chromatic',
      btnSettingsShort: 'Settings',
      btnSaveLiveShort: 'Save',
      btnSaveFreeCustom: 'Save…',
      lblMonoOnly: 'MONO Only',
      lblBasicBassMonoRec: '⚠ Low Bass · MONO Recommended',
      lblStrobeAngle: 'Strobe Angle',
      lblProLockRange: 'In-Tune Color',
      lblPedalMaxLen: 'Max Pedal Len',
      lblScreenMaxLen: 'Max Screen Len',
      lblBasicLockTol: 'In-Tune Window',
      optBasicTolNormal: 'Normal (±3¢)',
      optBasicTolStrict: 'Strict (±1.5¢)',
      lblStompBay: 'Footswitch · Grille',
      lblInputMutedPill: '⏸ INPUT MUTED · Tap to Resume',
      lblStrOrder: 'String Order',
      optOrderLow: 'Last #N 1st',
      optOrderNum: '#1 Str 1st',
      lblCentPrec: 'Display Precision',
      lblCFMarkers: 'C·F String Marks',
      lblLowHzWarn: 'Low-Hz Line Tip',
      lblLowHzBadge: '⚠ Sub-55Hz · Line / Pickup Recommended',
      lblStrobeBands: 'Strobe Bands',
      optBands4: '4-Band (1f–4f)',
      optBands3Oct: '3-Oct (1f·2f·4f)',
      lblAddDir: 'Add/Rem Side',
      optAddLow: 'Last (#N) Side',
      optAddHigh: '#1 String Side',
      btnResetStrings: 'Reset',
      btnResetAll: '↺ Reset All',
      btnCancel: 'Cancel',
      btnDone: 'Done',
      lblSubTuning: 'Tuning',
      btnPitchEdit: 'Edit Pitch',
      btnPitchEditShort: 'Pitch…',
      btnSemiDown: 'Semitone Down (♭)',
      btnSemiUp: 'Semitone Up (♯)',
      btnAdvHdr: 'Advanced',
      btnResetHdr: 'Reset',
      btnLang: 'Language',
      btnHelp: 'Help',
      btnAbout: 'About',
      mdlSmart: 'Smart',
      mdlClipOled: 'Clip OLED',
      mdlClipLcd: 'Clip LCD',
      lblBasicNeedleSnap: 'Needle Snap',
      lblBasicIdleNeedle: 'Show Idle Needle',
      lblGreenStrShort: 'Tuned String Green',
      lblBasicOctaveShort: 'String Oct (E₂)',
      lblBasicStrNumShort: 'String Number',
      msgSelectStrFirst: 'Select a string first to adjust pitch',
      lblClickShort: 'Control Click',
      lblTestBarShort: 'Simulator Bar',
      lblVolTagBasic: 'Click',
      lblVolTagPro: 'Sound',
      lblChrBarShort: '12-Note Bar',
      chrBarAutoShort: 'On Lock',
      lblScreenShort: 'Screen',
      lblBodyShort: 'Body Color',
      advTabDsp: 'A4 · Input',
      advTabNotation: 'Notation',
      advTabWind: 'Wind · Just',
      lblAdvA4Pitch: 'Reference Pitch (A4)',
      lblAdvA4Coarse: 'Coarse (1 Hz Step)',
      lblAdvA4Fine: 'Fine (.0 ~ .9 Decimal)',
      lblAdvInputProf: 'Input Profile',
      optInputMic: 'Mic (MIC)',
      optInputPickup: 'Line · Pickup (LINE)',
      lblAudioInputRoute: 'Audio Input',
      optRouteBuiltin: 'Built-in Mic',
      optRouteExternal: 'External (Line)',
      lblNoiseSupp: 'Noise Filter',
      optNoiseStd: 'Standard',
      optNoiseStrong: 'Strong',
      lblAdvNoiseGate: 'Noise Gate (Default -66 dB)',
      lblAdvNoteSys: 'Note Naming System',
      lblAdvAccMode: 'Accidental Priority',
      optAccAuto: 'Default (C♯/E♭)',
      optAccSharp: '♯ Only',
      optAccFlat: '♭ Only',
      lblAdvWhiteMode: 'White-Key Enharmonics',
      optWhiteOff: 'Standard',
      lblAdvScalePreview: '12-Semitone Live Preview',
      lblAdvTranspose: 'Wind Transposition Key (Chromatic)',
      optTransC: 'Key of C (Concert)',
      optTransBb: 'Key of B♭ (Trumpet · Tenor)',
      optTransEb: 'Key of E♭ (Alto · Bari)',
      optTransF: 'Key of F (French Horn)',
      lblAdvAuxScale: 'Auxiliary Cent Scale (Top Linear Bar)',
      optAuxOff: 'Off',
      optAuxLinear: 'Linear (±50¢)',
      optAuxZoom: 'Center Zoom',
      optJustThirds: 'Just Major (-13.7¢) & Minor (+15.6¢) 3rd Color Ticks',
      txtWindHint: 'When enabled, displays a top horizontal cent scale with a live pointer and unlocks beatless Just 3rd color ticks (M3 / m3).',
      lblBasicModel: 'Model',
      lblBasicNoteSys: 'Note Names',
      optBasicAccAuto: 'Default',
      optBasicAccSharp: '♯ Priority',
      optBasicAccFlat: '♭ Priority',
      txtBasicLcdSoHint: 'On Clip-LCD, Sol is shown as 2-slot So to fit the segment glass mask.',
      lblStrobeMode: 'Strobe Mode',
      lblStrobeLcdDisabled: 'Strobe (No LCD)',
      lblBasicOctave: 'Show Octave Subscript on Strings (e.g. E₂)',
      lblClickSound: 'Play subtle click sound on button taps',
      lblShowTestBar: 'Show Test Sound / Simulator Bar',
      lblVolumeBoost: 'Control Click Volume',
      lblProVolume: 'Guide Tone & Click Volume',
      lblChrBarMode: 'Chromatic 12-Note Bar',
      chrBarAuto: 'On Lock / Guide',
      chrBarAlways: 'Always On',
      chrBarOff: 'Hidden',
      lblBackdrop: 'Backdrop Brightness',
      lblScreenColor: '4-Stage Strobe Screen Theme',
      lblPedalBody: 'Pedal Finish',
      navNotation: 'Note Naming & Enharmonics',
      navDsp: 'A4 Pitch (390–490Hz) & Input DSP',
      navWind: 'Wind Transpose & Just 3rds',
      inTune: '✓ IN TUNE',
      flat: 'FLAT ♭',
      sharp: 'SHARP ♯',
      autoOn: 'Auto Detect',
      autoLocked: 'Locked',
      btnChrAddStr: 'Add Str',
      btnShow12Notes: '12 Notes',
      droneOff: 'Guide Tone',
      droneOn: 'Stop Guide',
      dlgPresetTitle: 'Instrument Preset',
      catChromatic: 'Chromatic',
      catGuitar: 'Guitar',
      catBass: 'Bass',
      catBowed: 'Bowed',
      catPlucked: 'Plucked·Harp',
      catIdiophone: 'Idiophone',
      catCustom: 'Custom',
      lblSelectedDraft: 'Selected:',
      lblSelectInst: 'Instrument',
      btnNewCustom: '+ New Custom',
      btnResetCustoms: '↺ Reset Customs',
      msgConfirmResetCustoms: 'Reset custom presets back to the 2 default starters?',
      btnConfirmResetExec: 'Reset Now',
      btnSaveCustom: 'Save',
      changelog018_1: 'MONO catches up faster when the pitch settles after a tuning adjustment',
      changelog018_2: 'Reduced pitch jumps as the sound returns after a deep beat minimum',
      changelog018_3: 'Improved tracking of fading notes when the second or third harmonic remains strong',
      changelog017_1: 'MONO follows fading notes longer while the fundamental is still audible',
      changelog017_2: 'Reduced dropouts when a steady low note resembles a harmonic of a lower pitch',
      changelog017_3: 'Faster fine tuning response when the sound returns after a deep beat minimum',
      changelog016_1: 'MONO picks up more quiet attacks and short notes on plucked strings and tuned percussion',
      changelog016_2: 'Improved detection near power-line harmonics and tracking of fading high notes',
      changelog016_3: 'Reduced false low notes when bass strings ring together through a pickup',
      changelog015_1: 'MONO picks up fast changes between high notes more reliably',
      changelog015_2: 'Strong noise suppression now detects more quiet notes at the top of the range',
      changelog015_3: 'Reduced false octave jumps when a harmonic swells and improved tracking of new octave attacks',
      changelog014_1: 'MONO recognizes wider pitch changes while the previous note rings',
      changelog014_2: 'Reduced false bass readings from overlapping notes and jumps to bright overtones',
      changelog014_3: 'Updated Android 16 support for screen edges, Back navigation and microphone handling',
      changelog013_1: 'MONO follows new notes more reliably over ringing strings and tines',
      changelog013_2: 'Reduced false bass readings and jumps to higher partials during decay',
      changelog013_3: 'Faster tuning response when several partials move together',
      changelog012_1: 'MONO picks up quick note changes more reliably while the previous note rings',
      changelog012_2: 'Reduced jumps to high overtones on instruments such as the kalimba',
      changelog012_3: 'Improved octave recognition when the lower note is still audible',
      changelog011_1: 'MONO uses the spacing of a ringing string’s overtones to distinguish new high notes',
      changelog011_2: 'Reduced jumps to the fourth or fifth harmonic during tuning',
      changelog011_3: 'Standard mode checks for faint high notes masked by piano action noise',
      changelog010_1: 'MONO keeps the original note more reliably when its third harmonic grows louder',
      changelog010_2: 'Improved note recovery during tuning when the fundamental briefly weakens',
      changelog010_3: 'Checks for a separate high note before favoring the lower pitch',
      changelog010_4: 'Reduced false low readings on sustained bass notes with clear harmonics',
      changelog009_1: 'MONO responds faster to sustained tuning movements when the pitch reading stalls',
      changelog009_2: 'Improved tracking using consistent motion across several partials',
      changelog009_3: 'Preserved the existing note detection and independent harmonic strobe safeguards',
      changelog008_1: 'MONO detects short high notes more reliably, even with a sharp impact at the start',
      changelog008_2: 'Reduced overtone errors on pitched percussion, plucked strings and ringing glass',
      changelog008_3: 'Improved pitch tracking on bowed strings and bass notes with a weak fundamental',
      changelog008_4: 'Improved upward octave changes when a lower note is still ringing',
      changelog007_1: 'MONO tracks fine tuning adjustments faster with fewer dropouts',
      changelog007_2: 'Improved MONO detection of short C7–C8 notes and resonant pitched percussion',
      changelog007_3: 'Extended MONO detection at both ends of C0–C8 across the 390–490 Hz A4 range',
      changelog006_1: 'Improved initial detection of soft high notes in MONO and fixed missed notes around 1,150–1,160 Hz',
      changelog006_2: 'Stopped holding the previous note after MONO confirms a new high note',
      changelog006_3: 'Aligned the input and reference signals in time for strobe phase calculations',
      changelog006_4: 'Separated MONO and POLY processing into independent modules',
      changelog006_5: 'Reduced the height of the version history window and enabled vertical scrolling',
      changelog006_6: 'Fixed a tuning display error in older WebViews without rounded rectangle support',
      changelog005_1: 'Added conditional 48 kHz split-band high-frequency harmonic sidecar (4.5-19.2 kHz 2f-4f verification & strobe sync with zero bass CPU overhead)',
      changelog005_2: 'Enhanced top-octave sensitivity, key-knock rejection, and all-register legato & upward-octave transitions',
      changelog005_3: 'Improved buzzing-string and short high-pluck detection while reducing multi-string octave and subharmonic jumps',
      changelog005_4: 'Refined Standard and Strong noise suppression phase-consensus stability and balance, and more',
      changelog004_1: 'Improved fine tuning responsiveness during late decay',
      changelog004_2: 'Improved ultra-high-register pitch detection',
      changelog004_3: 'Improved preset auto-snap range, semitone boundary display, and more',
      changelog003_1: 'Improved tuning responsiveness during sustain and decay',
      changelog003_2: 'Enhanced low-frequency sensitivity, accuracy, and harmonic strobe sync',
      changelog003_3: 'Improved 50/60 Hz mains-hum rejection, chromatic CPU optimization, and more',
      changelog002_1: 'Improved low-frequency tracking accuracy and ambient noise suppression',
      changelog002_2: 'Optimized performance and UI responsiveness',
      changelog002_3: 'Improved settings options and UI',
      changelog001_1: 'Initial working build',
      changelog001_2: 'Optical strobe and polyphonic (POLY) tuning',
      changelog001_3: 'Built-in mic and external USB / line input',
      simBtnSim: 'Simulator',
      simBtnMic: 'Live Mic',
      simBtnPluck: 'Pluck Note',
      simBtnStrum: 'POLY Strum',
      simBtnZero: '0.0¢ In Tune',
      lblBuilderPresetName: 'Preset Name',
      lblBuilderNotationLink: 'Linked Note Notation',
      optBuilderNotAuto: 'Default (C♯ / E♭)',
      optBuilderNotSharp: '♯ Only (D♯ · A♯)',
      optBuilderNotFlat: '♭ Only (D♭ · G♭)',
      optBuilderNotSharpWhite: '♯ Only + E♯ · B♯',
      optBuilderNotFlatWhite: '♭ Only + F♭ · C♭',
      lblBuilderStrList: 'String List (Low → High)',
      btnBuilderAddStr: '+ Add String',
      lblBuilderImportJson: 'Import from JSON',
      btnBuilderApplyJson: 'Apply',
      phBuilderAlias: 'Alias',
      defaultCustomTuningName: 'Custom Tuning',
      defaultCustomFallbackName: 'Custom',
      defaultFreeCustomName: 'Custom {count}-Str',
      notBadgeFlatWhite: '♭ Only + C♭·F♭',
      notBadgeSharpWhite: '♯ Only + E♯·B♯',
      notBadgeFlat: '♭ Only',
      notBadgeSharp: '♯ Only',
      notBadgeDefault: 'Default',
      optAccGerAuto: 'Default (Cis/Es)',
      optAccGerSharp: '-is Only (Dis·Ais)',
      optAccGerFlat: '-es Only (Des·Ges)',
      optWhiteGerOff: 'Standard (E·F·H·C)',
      optAccSolAuto: 'Default (Do♯/Mi♭)',
      optWhiteSolOff: 'Standard',
      extReasonBaseA3: 'Base A3',
      extReasonStdLow: 'Standard Extension',
      extReasonDiatonicLow: 'Diatonic Scale',
      extReasonIntervalLow: '-{step}st Interval',
      extReasonFourthLow: '-5 Semitones',
      extReasonStdHigh: 'Standard High Ext',
      extReasonDiatonicHigh: 'Diatonic High',
      extReasonIntervalHigh: '+{step}st High',
      extReasonFourthHigh: '+5 Semitones',
      extReasonRestored: 'Restored Base String',
      customTuningSub: '{count}-Str · {badge}',
      lblOffUpper: 'OFF',
      addRoleLastMax: '#{max} · Last Str',
      addRoleLastPlus: 'Last (#2+) Side',
      addRoleFirst: '#1 String Side',
      lblFreeCustom: 'Free Custom',
      fmtCountStrLong: '{count}-Str',
      fmtCountStrCompact: '{count}S',
      sideLeftEnd: '‹ Left end',
      sideRightEnd: 'Right end ›',
      tipDirToggleDynamic: 'Current: {side} ({role}) · Tap to flip direction',
      lblSelectPresetBtn: 'Select Preset{key}',
      lblSelectOctave: 'Select Octave',
      chrTransWrittenConcert: 'Written {written} (Concert {concert})',
      chrRefOctHint: 'Ref Oct {oct} ({note}) · Open 12 Notes to lock',
      tipOutOfRange: 'Outside C₀–C₈ range',
      tipTapLockNote: 'Tap to lock note · tap again for auto-detect',
      tagBaseZero: 'BASE (0)',
      tagStdZero: 'STD (0)',
      tagIndivSuffix: ' · Indiv',
      tagBase: 'BASE',
      tagStd: 'STD',
      tagStdRulerSub: '0',
      pedScopeSingle: 'Single (#{num} {note})',
      pedScopeAll: 'All Strings ({count})',
      pedTitleAllHtml: '<strong>All {count} Strings</strong>',
      pedStringPrefix: '#{num}',
      pedBtnAllDown: '⇊ All Down (♭)',
      pedBtnAllUp: 'All Up (♯) ⇈',
      canvasReady: 'READY',
      canvasPolyCount: 'POLY · {count}S',
      canvasProPolyHint: 'Tap a string label to lock MONO',
      canvasBasicPolyHint: 'POLY Multi-String · Tap lane for MONO',
      monoReasonSingle: '1-String',
      monoReasonMulti: '{count}-Strings',
      valFit: 'Fit',
      valMax: 'Max',
      dlgTitleSettings: 'Settings',
      dlgTitleAdvSettings: 'Advanced Settings',
      lblSavedCustomsCount: 'Saved Customs ({count})',
      statusPending: '● Pending',
      statusActive: 'Active',
      emptyCustomsHtml: 'No custom presets.<br/>Tap <strong>+ New Custom</strong> or <strong>↺ Reset Customs</strong> to restore the 2 defaults.',
      btnEditShort: 'Edit',
      btnDelShort: 'Del',
      lblModeGuide: 'Mode Guide',
      guideFreeCustomHtml: '<strong>Free Custom (Disposable)</strong> · Build 1–49 strings on the fly from 1-Str (A3) using <strong>[- / +]</strong>, <strong>▼♭│♯▲</strong>, and <strong>Pitch…</strong>. Never saved; resets on preset switch or reload.',
      guideChromaticHtml: '<strong>Chromatic (Full)</strong> · Auto-detects all 12 semitones freely. You can also tap <strong>[+]</strong> on the deck to jump straight into 1-Str Free Custom.',
      guidePickInstHtml: 'Currently selected: <strong>{inst}</strong>. Pick an instrument above to select its default tuning.',
      lblTuningForInst: 'Tuning ({inst})',
      dlgTitleSaveFreeCustom: 'Save Free Custom as Preset',
      dlgTitleCustomBuilder: 'Custom Preset Builder',
      helpBodyHtml: '<div style="display:grid; gap:9px; font-size:12.5px; line-height:1.52;"><div><strong>Mode Switch (Basic / Pro):</strong> Toggle between the simple needle/clip tuner (<strong>Basic</strong>) and the multi-instrument 4-harmonic strobe pedal (<strong>Pro</strong>).</div><div><strong>Single &amp; Multi-String (MONO / POLY):</strong> <strong>MONO</strong> auto-detects each string with full precision; on supported presets, tap <strong>POLY</strong> to scan all strings at once and tap any lane to return to <strong>MONO</strong>.</div><div><strong>Reading the Display:</strong> Flat (<strong>♭</strong>) indicates left and sharp (<strong>♯</strong>) indicates right; pitch aligns with the target as the needle centers or the strobe pattern comes to rest.</div><div><strong>String Lock &amp; Pitch Shift:</strong> Tap a tuning peg (Basic) or string/note button (Pro) to lock onto a note (tap again for auto-detect), then use <strong>▼♭ │ ♯▲</strong> or <strong>Pitch…</strong> for semitone shifts.</div><div><strong>String Stepper &amp; Guide Tone (Pro):</strong> Adjust string count with <strong>&minus; / +</strong> (tap <strong>‹ NS ›</strong> to flip end direction), set reference pitch with <code>440</code>·<code>442</code>, play <strong>Guide Tone</strong>, or tap <strong>MIC / LINE</strong> on screen to mute input.</div></div>',
      aboutAppFullTitle: 'Instrument Tuner 110',
      aboutHistoryTitle: 'Version History',
      aboutPrivacyTitle: 'Privacy Policy',
      aboutLeadDesc: 'An everyday and precision instrument tuner.',
      aboutSubDesc: 'Tune quickly and easily on a clean, clear screen.',
      aboutPrivacyBody: 'This app never collects, stores, or transmits any personal data or microphone audio, and contains zero ads or analytics SDKs.',
      ariaBackToAbout: 'Back to app information',
      lblUsbAudioDevice: 'USB Audio Device',
      extDlgTitleUnified: 'USB Audio Device Connected',
      extDlgLeadUnified: 'Choose which audio input to use for tuning.',
      extCardExternalTitle: 'Tune with Connected Device',
      extCardExternalSub: 'Pickup, audio interface, or external USB mic input',
      extCardBuiltinTitle: 'Keep Built-in Microphone',
      extCardBuiltinSub: 'Tune via phone mic (for DACs, speakers, headphones, etc.)',
      extRememberDevice: 'Don\'t ask again for this device ({device})',
      extRememberStatic: 'Don\'t ask again for this device',
      extFootNote: 'You can switch anytime in Settings > Audio Input.',
      dlgConfirmResetBasicTitle: 'Reset Basic Settings?',
      dlgConfirmResetBasicMsg: 'Restore all Basic mode display and audio settings back to their defaults?',
      dlgConfirmResetProTitle: 'Reset Pro Settings?',
      dlgConfirmResetProMsg: 'Restore Pro settings back to their defaults? Your selected instrument and custom presets will be kept.',
      dlgConfirmDelCustomTitle: 'Delete Custom Preset?',
      dlgConfirmDelCustomMsg: 'Delete \'{name}\'? This action cannot be undone.',
      dlgConfirmResetCustomsTitle: 'Reset Custom Presets?',
      dlgConfirmResetCustomsMsg: 'Restore the custom preset list back to the 2 default starter presets?',
      btnConfirmResetAction: 'Reset',
      btnConfirmDeleteAction: 'Delete',
      toastDeletedCustom: 'Deleted \'{name}\'.',
      toastLiveMicOn: 'Live audio input enabled.',
      toastLiveMicNativeOnly: 'Live audio input runs via the Android C++ engine.',
      toastSwitchedExternal: 'Switched to external audio input.',
      toastUsingBuiltin: 'Using built-in microphone.',
      toastExtDisconnected: 'External input disconnected; using built-in mic.',
      toastExtRemembered: 'Connected to remembered external input ({device})',
      toastMicPermReq: 'Microphone permission is required.',
      toastFullRangeLimit: 'Reached full pitch range limit (C₀–C₈).',
      toastBasicRangeLimit: 'Basic mode is limited to ±12 semitones.',
      toastPitchRangeLimit: 'Reached pitch range limit (C₀–C₈).',
      toastJsonCopied: 'Preset JSON copied to clipboard.',
      toastEditCanceled: 'Changes canceled.',
      toastBassMonoSwitched: 'Switched to MONO mode for Bass.',
      toastFreeResetPreDock: 'Restored pitches to pre-edit baseline (0).',
      toastFreeResetA3: 'Reset Free Custom to 1-Str (A3).',
      toastPresetRestored: 'Restored original string count and tuning.',
      toastAllStringsReset: 'All strings reset to default tuning.',
      toastEnteredFreeCustom: 'Entered 1-Str Free Custom ({note})',
      toastAddedString: '+ Str #{num} {note} ({reason})',
      toastDirLeft: '‹ Switched to Left-end ({role})',
      toastDirRight: 'Switched to Right-end › ({role})',
      toastExitedFreeCustom: 'Exited Free Custom → Chromatic mode',
      toastClampedToLimit: 'Set to range limit {note} ({hz} Hz).',
      toastLowHzLineTip: 'Sub-55Hz strings track best via external line or pickup input.',
      toastBasicReset: 'Basic settings reset.',
      toastProReset: 'Pro settings reset (Instrument & custom presets preserved).',
      toastCustomsReset: 'Custom presets reset to the 2 default starters.',
      toastJsonLoaded: 'JSON preset loaded.',
      toastInvalidJson: 'Invalid JSON format.',
      toastSavedAppliedCustom: 'Saved & applied \'{name}\'',
      toastSavedCustom: 'Saved \'{name}\'',
      tipStrobeBands: 'Display all 4 harmonics (1f–4f) or pure octaves (1f·2f·4f without 3f)',
      tipLowHzWarn: 'Show line/pickup recommendation when tuning sub-55Hz strings via mic',
      tipBasicLockTol: 'In-tune green lock tolerance in Basic mode',
      tipBasicNeedleSnap: 'Smoothly pull the needle to 0 over ~100 ms when in tune',
      tipBasicIdleNeedle: 'Show needle at center even when no note is detected (default OFF)',
      tipBasicGreenStr: 'Highlight tuned strings in green on the headstock',
      tipProGreenStr: 'Highlight tuned string buttons in green (OFF by default)',
      tipCentPrec: 'Cent readout precision on Pro display (0.01¢ unlocks on LINE input)',
      tipCentPrecMicLocked: '0.01¢ precision unlocks when using LINE / external input',
      tipHudMuteToggle: 'Tap MIC / LINE status to toggle input mute',
      tipNoiseSuppLineOff: 'Noise Filter is bypassed automatically on LINE / external input',
      tipAddDir: 'End where strings are added or removed with [−/+]',
      tipResetStrAndTuning: 'Reset string count & tuning',
      tipProAdvActive: 'Non-default advanced settings are active',
      tipBasicAdvActive: 'Non-default advanced settings are active',
      tipDeckVol: 'Guide tone & control click volume',
      tipProVol: 'Guide tone & control click volume',
      tipBasicResetAll: 'Reset all strings to default pitch',
      tipSemiDown: 'Semitone down (-1 semitone)',
      tipSemiUp: 'Semitone up (+1 semitone)',
      tipPedRuler: 'Tap a note or swipe left/right to adjust pitch',
      tipAudioRoute: 'Choose built-in microphone or connected external line / USB input',
      tipOpenPitchEdit: 'Open pitch editor for single string or all strings',
      tipPedalMaxLen: 'Maximum outer pedal height in portrait layout',
      tipScrMaxLen: 'Maximum strobe screen height-to-width ratio (50%–Max, default 75%)',
      tipStrobeAngle: 'Strobe arc angle (0°–360° in 15° steps, default 75°)',
      tipAboutApp: 'App information',
      tipNoiseSupp: 'Choose Strong in loud fan, AC, or noisy room environments',
      tipProLockRange: 'In-tune strobe green highlight threshold (OFF by default, or ±0.1¢ to ±2.0¢)',
      tipBasicVol: 'Control click sound volume',
      tipShow12Bar: 'Show 12-note bar (tap a note to lock, tap again for auto-detect)',
      tipChrAddStr: 'Exit Chromatic and enter 1-Str Free Custom',
      tipLcdNoStrobe: 'Strobe mode is unavailable on the segment Clip-LCD model',
      tipOpenA4Cal: 'Tap to open A4 pitch calibration',
      tipSwitchToMono: 'Tap to switch to precision MONO mode',
      tipPickOctave: 'Tap to select reference octave (Oct 0–8)',
      tipFootswitch: 'Tap to toggle input mute and guide tone mute',
      tipOpenInputProf: 'Tap to open Input Profile (MIC / LINE)',
      tipTapResume: 'Tap to resume tuning',
      tipFlipAddDir: 'Tap to flip string add/remove end (‹ Left / Right ›)',
      tipBasicStrNum: 'Show string number next to note name on display (default OFF)',
      tipA4_440: 'Standard 440.0 Hz',
      tipStompBay: 'Show bottom metal MUTE footswitch and speaker grilles',
      tipCFMarkers: 'Highlight C-family (red) and F-family (blue) strings for harp/gayageum',
      tipA4_442: 'Ensemble 442.0 Hz',
      tipBasicOctave: 'Show octave subscript on headstock string buttons',
      tipStrOrder: 'Left-to-right string slot display order',
      tipSaveFreeCustom: 'Save Free Custom as new preset',
      tipStrStepper: 'Temporarily add or remove strings on current preset (1–49 strings)',
      ariaOpenA4Cal: 'Open A4 calibration',
      ariaBasicAcc: 'Basic accidental priority',
      ariaResetBasic: 'Reset Basic settings',
      ariaBasicNaming: 'Basic note naming',
      ariaBasicLockTol: 'Basic in-tune window',
      ariaProAdvTabs: 'Pro advanced settings tabs',
      ariaProVol: 'Pro guide tone volume',
      ariaResetPro: 'Reset Pro settings',
      ariaSingleStrSemi: 'Single string semitone shift',
      ariaOpenAdv: 'Open advanced settings',
      ariaAdjustOctave: 'Adjust reference octave',
      ariaClose: 'Close',
      ariaBack: 'Back',
      ariaBackToList: 'Back to list',
      ariaAuxScale: 'Auxiliary cent scale mode',
      ariaStrobeAngle: 'Strobe display angle (15-degree steps)',
      ariaInstCategories: 'Instrument categories',
      ariaOctDown: 'Octave down',
      ariaOctUp: 'Octave up',
      ariaDeckVolSlider: 'External volume slider',
      ariaToggleMute: 'Toggle mute',
      ariaPitchEditDock: 'Pitch edit bar',
      ariaPitchEditScope: 'Pitch edit scope',
      ariaQuickSemi: 'Quick semitone shift',
      ariaSimPitchOffset: 'Simulator pitch offset',
      ariaToggleInputMute: 'Toggle tuner input mute',
      ariaRemoveStr: 'Remove string',
      ariaBasicVol: 'Sound effect volume'
    },
    ko: {
      btnChromatic: '크로매틱',
      btnSettingsShort: '설정',
      btnSaveLiveShort: '저장',
      btnSaveFreeCustom: '저장…',
      lblMonoOnly: 'MONO 전용',
      lblBasicBassMonoRec: '⚠ 베이스 저음역 · MONO 조율 권장',
      lblStrobeAngle: '스트로브 각도',
      lblProLockRange: '정조율 색상 범위',
      lblPedalMaxLen: '기기 최대 길이',
      lblScreenMaxLen: '화면 최대 길이',
      lblBasicLockTol: '정조율 판정',
      optBasicTolNormal: '일반 (±3¢)',
      optBasicTolStrict: '정밀 (±1.5¢)',
      lblStompBay: '풋스위치 · 그릴',
      lblInputMutedPill: '⏸ INPUT MUTED · 탭하여 재개',
      lblStrOrder: '현 표시순서',
      optOrderLow: '끝번줄부터',
      optOrderNum: '1번줄부터',
      lblCentPrec: '표시 정밀도',
      lblCFMarkers: 'C·F 현 마커',
      lblLowHzWarn: '초저음 외부입력 안내',
      lblLowHzBadge: '⚠ 55Hz 미만 저음 · 외부 라인/픽업 권장',
      lblStrobeBands: '스트로브 배음',
      optBands4: '4단 (1f–4f)',
      optBands3Oct: '3단 (1f·2f·4f)',
      lblAddDir: '현 증감 방향',
      optAddLow: '끝번줄 쪽',
      optAddHigh: '1번줄 쪽',
      btnResetStrings: '원복',
      btnResetAll: '↺ 전체 원복',
      btnCancel: '취소',
      btnDone: '완료',
      lblSubTuning: '세부 튜닝 선택',
      btnPitchEdit: '음정 편집',
      btnPitchEditShort: '음 편집…',
      btnSemiDown: '반음 내림 (♭)',
      btnSemiUp: '반음 올림 (♯)',
      btnAdvHdr: '고급 설정',
      btnResetHdr: '초기화',
      btnLang: '언어',
      btnHelp: '도움말',
      btnAbout: '정보',
      mdlSmart: '스마트',
      mdlClipOled: '클립 OLED',
      mdlClipLcd: '클립 LCD',
      lblBasicNeedleSnap: '정조율 바늘 스냅',
      lblBasicIdleNeedle: '대기 시 바늘 표시',
      lblGreenStrShort: '조율 완료 줄 녹색',
      lblBasicOctaveShort: '줄 옥타브 (E₂)',
      lblBasicStrNumShort: '줄 번호 표시',
      msgSelectStrFirst: '조절할 줄을 먼저 선택해 주세요',
      lblClickShort: '조작음',
      lblTestBarShort: '테스트 사운드 바',
      lblVolTagBasic: '조작음',
      lblVolTagPro: '가이드음',
      lblChrBarShort: '12음 바',
      chrBarAutoShort: '고정·가이드',
      lblScreenShort: '화면 테마',
      lblBodyShort: '바디 마감',
      advTabDsp: 'A4 · 감도',
      advTabNotation: '음명 · 표기',
      advTabWind: '관악 · 화음',
      lblAdvA4Pitch: '기준 피치 (A4)',
      lblAdvA4Coarse: '조동 (1 Hz 정수)',
      lblAdvA4Fine: '미동 (0.0 ~ 0.9 끝자리)',
      lblAdvInputProf: '입력 프로필',
      optInputMic: '마이크 (MIC)',
      optInputPickup: '라인 · 픽업 (LINE)',
      lblAudioInputRoute: '오디오 입력',
      optRouteBuiltin: '내장 마이크',
      optRouteExternal: '외부 (라인·USB)',
      lblNoiseSupp: '주변 소음 억제',
      optNoiseStd: '표준',
      optNoiseStrong: '강함',
      lblAdvNoiseGate: '노이즈 게이트 (기본 -66 dB)',
      lblAdvNoteSys: '음명 체계',
      lblAdvAccMode: '반음(흑건) 표기 우선순위',
      optAccAuto: '기본 (C♯/E♭)',
      optAccSharp: '♯ 전용',
      optAccFlat: '♭ 전용',
      lblAdvWhiteMode: '백건 이명동음 확장 (위 ♯/♭ 열 정렬)',
      optWhiteOff: '기본 (자연음)',
      lblAdvScalePreview: '실시간 12반음계 미리보기',
      lblAdvTranspose: '관악기 이조 키 (크로매틱 기보음 표시)',
      optTransC: 'C조 (실음 · 플루트)',
      optTransBb: 'B♭조 (트럼펫 · 테너)',
      optTransEb: 'E♭조 (알토 · 바리톤)',
      optTransF: 'F조 (호른)',
      lblAdvAuxScale: '보조 센트 눈금 방식 (상단 수평 바)',
      optAuxOff: '꺼짐',
      optAuxLinear: '균등 (±50¢)',
      optAuxZoom: '중심확대 (줌)',
      optJustThirds: '순정 장3도(-13.7¢) · 단3도(+15.6¢) 색 눈금',
      txtWindHint: '보조 눈금을 켜면 상단에 수평 센트 눈금과 이동 포인터가 표시되며, 하위의 무맥놀이 순정 3도 색 눈금(M3 / m3)을 함께 켤 수 있습니다.',
      lblBasicModel: '외형 모델',
      lblBasicNoteSys: '음명 표기',
      optBasicAccAuto: '기본',
      optBasicAccSharp: '♯ 우선',
      optBasicAccFlat: '♭ 우선',
      txtBasicLcdSoHint: '클립 LCD 세그먼트 화면에서는 2슬롯 마스크 규격에 맞춰 Sol이 So로 표시됩니다.',
      lblStrobeMode: '스트로브 모드',
      lblStrobeLcdDisabled: '스트로브 (LCD 불가)',
      lblBasicOctave: '줄 음이름 옆 옥타브 숫자 표시 (예: E₂)',
      lblClickSound: '버튼 조작 시 짧은 클릭음을 재생합니다',
      lblShowTestBar: '테스트 사운드 · 시뮬레이터 바 표시',
      lblVolumeBoost: '조작음 음량',
      lblProVolume: '가이드 음 · 조작음 음량',
      lblChrBarMode: '크로매틱 모드 하단 12음 바 표시',
      chrBarAuto: '고정 · 가이드 음 시',
      chrBarAlways: '항상 표시',
      chrBarOff: '숨김',
      lblBackdrop: '배경 밝기',
      lblScreenColor: '4단 스트로브 스크린 테마',
      lblPedalBody: '페달 바디 마감',
      navNotation: '음명 · 이명동음 규칙',
      navDsp: 'A4 보정 (390–490Hz) · 입력 감도',
      navWind: '관악기 이조 · 합주 화음 가이드',
      inTune: '✓ IN TUNE',
      flat: 'FLAT ♭',
      sharp: 'SHARP ♯',
      autoOn: '자동 감지',
      autoLocked: '고정됨',
      btnChrAddStr: '현 추가',
      btnShow12Notes: '12음 표시',
      droneOff: '가이드 음',
      droneOn: '가이드 정지',
      dlgPresetTitle: '악기 프리셋',
      catChromatic: '크로매틱',
      catGuitar: '기타·확장',
      catBass: '베이스',
      catBowed: '찰현',
      catPlucked: '발현·하프',
      catIdiophone: '특수·체명',
      catCustom: '커스텀',
      lblSelectedDraft: '선택:',
      lblSelectInst: '악기 선택',
      btnNewCustom: '+ 새 커스텀',
      btnResetCustoms: '↺ 커스텀 초기화',
      msgConfirmResetCustoms: '커스텀 목록을 초기 상태(기본 2종)로 되돌릴까요?',
      btnConfirmResetExec: '초기화 실행',
      btnSaveCustom: '저장',
      changelog018_1: 'MONO에서 조율 후 음높이가 안정될 때 표시가 뒤늦게 따라오는 현상 완화',
      changelog018_2: '맥놀이로 작아졌던 소리가 다시 커질 때 음높이 표시가 튀는 현상 감소',
      changelog018_3: '소리가 잦아들 때 강하게 남은 2차·3차 배음을 기본음으로 오인하는 현상 감소',
      changelog017_1: 'MONO에서 기본음이 남아 있는 동안 잦아드는 음을 더 오래 추적',
      changelog017_2: '안정적으로 울리는 저음을 더 낮은 음의 배음으로 오인해 추적이 끊기는 현상 감소',
      changelog017_3: '맥놀이로 작아졌던 소리가 다시 커질 때 미세 조율 반응 개선',
      changelog016_1: 'MONO에서 약하게 시작하는 음과 짧게 울리는 발현악기·유율타악기 인식 개선',
      changelog016_2: '전원 주파수의 배음에 가까운 음의 검출과 잦아드는 고음 추적 개선',
      changelog016_3: '픽업 입력에서 저음 현이 겹쳐 울릴 때 잘못된 저음 표시 감소',
      changelog015_1: 'MONO에서 높은 음을 빠르게 이어 연주할 때 인식 개선',
      changelog015_2: '소음 억제를 강함으로 설정했을 때 작은 소리로 연주한 최고음역 인식 개선',
      changelog015_3: '배음이 강해질 때 옥타브가 튀는 현상 완화 및 실제 옥타브 전환 인식 개선',
      changelog014_1: 'MONO에서 이전 음의 잔향이 남은 상태로 음높이가 크게 바뀔 때 인식 개선',
      changelog014_2: '여러 음이 겹칠 때 생기는 가짜 저음과 강한 배음으로 튀는 현상 완화',
      changelog014_3: 'Android 16 대응 및 화면 가장자리, 뒤로 가기, 마이크 동작 개선',
      changelog013_1: 'MONO에서 현이나 칼림바 음판의 잔향이 남아 있을 때 새 음 인식 개선',
      changelog013_2: '실제보다 낮은 음을 표시하거나 감쇠 중 높은 부분음으로 튀는 현상 완화',
      changelog013_3: '여러 배음의 높이가 함께 변할 때 조율 반응 속도 개선',
      changelog012_1: 'MONO에서 이전 음의 여운이 남아 있을 때도 빠른 음 전환을 더 정확하게 감지',
      changelog012_2: '칼림바 등에서 높은 부분음으로 잘못 전환되는 현상 완화',
      changelog012_3: '낮은 음이 계속 울리는 동안 새로 연주한 한 옥타브 위 음의 인식 개선',
      changelog011_1: 'MONO에서 현의 배음 간격을 분석해 여운과 새로 연주한 고음을 구분',
      changelog011_2: '조율 중 4배음이나 5배음으로 잘못 전환되는 현상 완화',
      changelog011_3: '표준 모드에서 피아노 건반의 기계음에 가려진 약한 고음을 추가로 확인',
      changelog010_1: 'MONO에서 3배음이 강해져도 연주하던 음을 더 안정적으로 추적',
      changelog010_2: '조율 중 기본음이 잠시 약해진 뒤 다시 음을 잡는 동작 개선',
      changelog010_3: '낮은 음을 선택하기 전에 실제로 새 고음이 울렸는지 확인',
      changelog010_4: '배음이 뚜렷한 저음의 여운을 실제보다 낮은 음으로 잘못 인식하는 현상 완화',
      changelog009_1: 'MONO에서 음정 표시가 정체되는 지속음의 조율 반응 개선',
      changelog009_2: '여러 배음의 일관된 움직임을 활용한 음정 추적 개선',
      changelog009_3: '기존 음 인식과 배음별 독립 스트로브 보호 동작 유지',
      changelog008_1: 'MONO에서 타격음이 섞인 짧은 고음 인식 개선',
      changelog008_2: '유율 타악기, 발현악기, 유리잔의 울림에서 배음을 연주음으로 잘못 인식하는 현상 완화',
      changelog008_3: '기본음이 약한 찰현악기와 저음역의 음정 추적 개선',
      changelog008_4: '낮은 음의 잔향이 남아 있을 때 위 옥타브로의 전환 개선',
      changelog007_1: 'MONO에서 미세 조율 반응 속도 개선 및 일시적인 음 추적 끊김 완화',
      changelog007_2: 'MONO에서 C7~C8 구간의 짧은 고음과 울림이 긴 유율 타악기 소리 인식 개선',
      changelog007_3: 'A4 기준음 390~490 Hz 전 범위에서 MONO의 C0 부근 저음과 C8 부근 고음 감지 범위 확장',
      changelog006_1: 'MONO에서 약한 고음의 초기 인식 개선 및 1,150~1,160 Hz 구간의 검출 누락 수정',
      changelog006_2: 'MONO에서 새 고음을 확인한 뒤에도 이전 음이 표시되던 문제 수정',
      changelog006_3: '스트로브 위상 계산에서 입력 신호와 기준음의 시점 일치',
      changelog006_4: 'MONO와 POLY의 음정 분석 코드를 별도 모듈로 분리',
      changelog006_5: '버전별 변경사항 창의 높이를 줄이고 세로 스크롤 적용',
      changelog006_6: '구형 WebView에서 튜너 화면을 그릴 때 발생하던 오류 수정',
      changelog005_1: '48 kHz 조건부 대역 분할 고역 배음 사이드카 추가 (4.5~19.2 kHz 초고음 2~4배음 검증·스트로브 동기화 및 저음 CPU 부하 보존)',
      changelog005_2: '초고음 감도 강화, 건반 충격·노크 오탐 차단 및 전 음역 레가토·상행 옥타브 전환 개선',
      changelog005_3: '버징 현 및 중고음·고음 단타 탄현 인식 개선과 다중 공명 옥타브·분수배 배음 오판 감소',
      changelog005_4: '표준·강함 노이즈 억제 모드 위상 합의 안정성 및 균형 개선 등',
      changelog004_1: '감쇠 후반 미세 조율 반응성 개선',
      changelog004_2: '초고음역 인식 개선',
      changelog004_3: '프리셋 자동 스냅 범위 및 반음 경계 표시 개선 등',
      changelog003_1: '서스테인·감쇠 구간 조율 반응성 개선',
      changelog003_2: '저음 감도·정확도 및 배음 스트로브 동기화 강화',
      changelog003_3: '전원 험(50/60Hz) 오검출 억제 및 크로매틱 엔진 연산 최적화 등',
      changelog002_1: '저음 추적 정확도 및 주변 소음 억제 개선',
      changelog002_2: '성능 및 화면 반응성 최적화',
      changelog002_3: '옵션 및 UI 개선',
      changelog001_1: '최초 동작 빌드',
      changelog001_2: '광학 스트로브 및 다중 현(POLY) 튜닝',
      changelog001_3: '내장 마이크 및 외부 USB·라인 입력 지원',
      simBtnSim: '시뮬레이터',
      simBtnMic: '실제 마이크',
      simBtnPluck: '단음 튕기기',
      simBtnStrum: 'POLY 스트럼',
      simBtnZero: '0.0¢ 정조율',
      lblBuilderPresetName: '프리셋 이름',
      lblBuilderNotationLink: '권장 음명 표기 연동',
      optBuilderNotAuto: '기본 (C♯ / E♭)',
      optBuilderNotSharp: '♯ 전용 (D♯ · A♯)',
      optBuilderNotFlat: '♭ 전용 (D♭ · G♭)',
      optBuilderNotSharpWhite: '♯ 전용 + E♯ · B♯',
      optBuilderNotFlatWhite: '♭ 전용 + F♭ · C♭',
      lblBuilderStrList: '구성 현 목록 (저음 → 고음)',
      btnBuilderAddStr: '+ 현 추가',
      lblBuilderImportJson: 'JSON 코드로 가져오기',
      btnBuilderApplyJson: '적용',
      phBuilderAlias: '별칭',
      defaultCustomTuningName: '커스텀 튜닝',
      defaultCustomFallbackName: '커스텀',
      defaultFreeCustomName: '커스텀 {count}현',
      notBadgeFlatWhite: '♭전용 + C♭·F♭',
      notBadgeSharpWhite: '♯전용 + E♯·B♯',
      notBadgeFlat: '♭전용',
      notBadgeSharp: '♯전용',
      notBadgeDefault: '기본 표기',
      optAccGerAuto: '기본 (Cis/Es)',
      optAccGerSharp: '-is 전용 (Dis·Ais)',
      optAccGerFlat: '-es 전용 (Des·Ges)',
      optWhiteGerOff: '기본 (E·F·H·C)',
      optAccSolAuto: '기본 (Do♯/Mi♭)',
      optWhiteSolOff: '기본 (Mi·Fa·Si·Do)',
      extReasonBaseA3: '기준현 A3 생성',
      extReasonStdLow: '표준 다현 확장',
      extReasonDiatonicLow: '온음계 음도 추론',
      extReasonIntervalLow: '-{step}반음 간격 확장',
      extReasonFourthLow: '완전4도(-5반음)',
      extReasonStdHigh: '표준 고음 확장',
      extReasonDiatonicHigh: '온음계 고음 추론',
      extReasonIntervalHigh: '+{step}반음 고음 확장',
      extReasonFourthHigh: '완전4도(+5반음)',
      extReasonRestored: '기본 현 복원',
      customTuningSub: '{count}현 · {badge}',
      lblOffUpper: '꺼짐',
      addRoleLastMax: '{max}번·끝번줄 쪽',
      addRoleLastPlus: '끝번줄(+2번) 쪽',
      addRoleFirst: '1번줄 쪽',
      lblFreeCustom: '자유 커스텀',
      fmtCountStrLong: '{count}현',
      fmtCountStrCompact: '{count}현',
      sideLeftEnd: '‹ 좌측 끝',
      sideRightEnd: '우측 끝 ›',
      tipDirToggleDynamic: '현재 {side} 증감 ({role}) · 탭하여 반대 방향으로 전환',
      lblSelectPresetBtn: '악기 프리셋 선택{key}',
      lblSelectOctave: '기준 옥타브 이동',
      chrTransWrittenConcert: '기보음 {written} (실음 {concert})',
      chrRefOctHint: '기준 Oct {oct} ({note}) · 12음 표시 시 선택 고정',
      tipOutOfRange: '지원 음역(C₀~C₈) 외',
      tipTapLockNote: '탭하여 음 고정 · 다시 탭하면 자동 감지',
      tagBaseZero: '기준 (0)',
      tagStdZero: '기본 (0)',
      tagIndivSuffix: ' · 개별조정',
      tagBase: '기준',
      tagStd: '기본',
      tagStdRulerSub: '기본',
      pedScopeSingle: '선택 줄 (#{num} {note})',
      pedScopeAll: '전체 현 일괄 ({count}줄)',
      pedTitleAllHtml: '<strong>전체 {count}현 일괄</strong>',
      pedStringPrefix: '{num}번줄',
      pedBtnAllDown: '⇊ 전체 반음 내림 (♭)',
      pedBtnAllUp: '전체 반음 올림 (♯) ⇈',
      canvasReady: '음 입력 대기',
      canvasPolyCount: 'POLY · {count}현',
      canvasProPolyHint: '현 라벨을 탭하면 MONO 고정',
      canvasBasicPolyHint: 'POLY 멀티현 · 현을 탭하면 MONO 확대',
      monoReasonSingle: '1현 단음',
      monoReasonMulti: '{count}현 다현',
      valFit: '화면 맞춤',
      valMax: '최대',
      dlgTitleSettings: '설정',
      dlgTitleAdvSettings: '고급 설정',
      lblSavedCustomsCount: '저장된 커스텀 ({count})',
      statusPending: '● 대기',
      statusActive: '적용됨',
      emptyCustomsHtml: '저장된 커스텀 프리셋이 없습니다.<br/>위의 <strong>+ 새 커스텀</strong>으로 추가하거나 <strong>↺ 커스텀 초기화</strong>로 기본 2종을 복원할 수 있습니다.',
      btnEditShort: '편집',
      btnDelShort: '삭제',
      lblModeGuide: '모드 안내',
      guideFreeCustomHtml: '<strong>자유 커스텀 (일회용)</strong> · 1현(A3)부터 <strong>[- / +]</strong>와 <strong>▼♭│♯▲ · 음 편집…</strong>으로 최대 49현까지 즉석 구성합니다. 별도로 저장되지 않으며, 다른 프리셋 선택이나 새로고침 시 초기화됩니다.',
      guideChromaticHtml: '<strong>크로매틱 (무제약)</strong> · 현 수 제약 없이 12반음계 전 음역을 자동 감지합니다. 데크의 <strong>[+]</strong> 버튼으로 자유 커스텀 1현으로 바로 진입할 수도 있습니다.',
      guidePickInstHtml: '현재 선택된 악기는 <strong>{inst}</strong>입니다. 위 악기를 누르면 해당 악기의 기본 튜닝이 선택됩니다.',
      lblTuningForInst: '세부 튜닝 ({inst})',
      dlgTitleSaveFreeCustom: '자유 커스텀을 프리셋으로 저장',
      dlgTitleCustomBuilder: '커스텀 프리셋 빌더',
      helpBodyHtml: '<div style="display:grid; gap:9px; font-size:12.5px; line-height:1.52;"><div><strong>모드 전환 (Basic / Pro):</strong> 상단 스위치로 간편한 바늘·클립형 튜너(<strong>Basic</strong>)와 다악기·4단 배음 스트로브 페달(<strong>Pro</strong>)을 전환합니다.</div><div><strong>단현 · 멀티현 모드 (MONO / POLY):</strong> 기본 <strong>MONO</strong>는 모든 현을 자동으로 정밀 추적하며, 다현 지원 프리셋에서는 <strong>POLY</strong>로 전체 현 상태를 스캔한 뒤 레인을 탭해 <strong>MONO</strong>로 바로 확대할 수 있습니다.</div><div><strong>바늘 · 스트로브 보기:</strong> 음이 낮으면(<strong>♭</strong>) 왼쪽, 높으면(<strong>♯</strong>) 오른쪽으로 표시·이동하며, 바늘이 중앙에 오거나 스트로브 패턴의 흐름이 멈출수록 기준 음정에 일치합니다.</div><div><strong>줄 · 음 고정 및 반음 조절:</strong> 헤드스톡 줄감개(Basic)나 현·음 버튼(Pro)을 탭하면 해당 음에 고정되며(재탭 시 자동 감지), <strong>▼♭ │ ♯▲</strong> 또는 <strong>음 편집…</strong>으로 반음·전체 음정을 조절합니다.</div><div><strong>현 증감 &amp; 가이드 음 (Pro):</strong> <strong>&minus; / +</strong>로 현 수를 가감하고 가운데 <strong>‹ N현 ›</strong>을 탭해 증감 방향을 바꿀 수 있으며, <code>440</code>·<code>442</code>로 기준 피치를 맞추고 <strong>가이드 음</strong>을 재생하거나 화면 좌상단 <strong>MIC / LINE</strong>을 탭해 입력을 뮤트할 수 있습니다.</div></div>',
      aboutAppFullTitle: '악기 튜너 110',
      aboutHistoryTitle: '버전별 변경사항',
      aboutPrivacyTitle: '개인정보처리방침',
      aboutLeadDesc: '간편한 일상 조율부터 정밀 세팅까지 아우르는 튜너입니다.',
      aboutSubDesc: '한눈에 들어오는 깔끔한 화면으로 빠르고 쉽게 맞출 수 있습니다.',
      aboutPrivacyBody: '본 앱은 어떠한 개인정보나 마이크 오디오도 수집·저장·전송하지 않으며 광고 및 분석 SDK를 포함하지 않습니다.',
      ariaBackToAbout: '앱 정보로 돌아가기',
      lblUsbAudioDevice: 'USB 오디오 장치',
      extDlgTitleUnified: 'USB 오디오 장치 연결됨',
      extDlgLeadUnified: '조율에 사용할 오디오 입력을 선택해 주세요.',
      extCardExternalTitle: '연결한 외부 장치로 조율',
      extCardExternalSub: '픽업 · 오디오 인터페이스 · 외부 USB 마이크 입력 사용',
      extCardBuiltinTitle: '스마트폰 내장 마이크 유지',
      extCardBuiltinSub: '조율은 본체 마이크로 계속 (DAC · 스피커 · 이어폰 등 출력 장치)',
      extRememberDevice: '이 장치({device})에서는 다음부터 묻지 않기',
      extRememberStatic: '이 장치에서는 다음부터 묻지 않기',
      extFootNote: '설정 > 오디오 입력에서 언제든 변경할 수 있습니다.',
      dlgConfirmResetBasicTitle: 'Basic 설정 초기화',
      dlgConfirmResetBasicMsg: 'Basic 모드의 화면 및 소리 설정을 모두 초기 기본값으로 되돌릴까요?',
      dlgConfirmResetProTitle: 'Pro 설정 초기화',
      dlgConfirmResetProMsg: 'Pro 모드의 설정을 초기 기본값으로 되돌릴까요? 현재 선택한 악기와 커스텀 프리셋은 그대로 유지됩니다.',
      dlgConfirmDelCustomTitle: '커스텀 프리셋 삭제',
      dlgConfirmDelCustomMsg: '\'{name}\' 프리셋을 삭제할까요? 삭제한 항목은 되돌릴 수 없습니다.',
      dlgConfirmResetCustomsTitle: '커스텀 목록 초기화',
      dlgConfirmResetCustomsMsg: '저장된 커스텀 프리셋 목록을 초기 기본 2종 상태로 되돌릴까요?',
      btnConfirmResetAction: '초기화',
      btnConfirmDeleteAction: '삭제',
      toastDeletedCustom: '\'{name}\' 프리셋이 삭제되었습니다.',
      toastLiveMicOn: '실시간 마이크 입력이 켜졌습니다.',
      toastLiveMicNativeOnly: '실시간 입력은 안드로이드 네이티브(C++ 엔진) 앱에서 동작합니다.',
      toastSwitchedExternal: '외부 입력(라인·USB)으로 전환되었습니다.',
      toastUsingBuiltin: '본체 내장 마이크로 조율합니다.',
      toastExtDisconnected: '외부 장치가 해제되어 내장 마이크로 전환되었습니다.',
      toastExtRemembered: '저장된 외부 입력({device})으로 연결됨',
      toastMicPermReq: '마이크 권한이 필요합니다. 설정에서 허용해 주세요.',
      toastFullRangeLimit: '현 간격 유지를 위해 전체 지원 음역(C₀~C₈) 끝에서 멈췄습니다.',
      toastBasicRangeLimit: 'Basic 모드에서는 ±12반음(1옥타브)까지 조절됩니다.',
      toastPitchRangeLimit: '지원 음역(C₀~C₈) 한계에 도달했습니다.',
      toastJsonCopied: '프리셋 JSON이 클립보드에 복사되었습니다.',
      toastEditCanceled: '편집을 취소하고 이전 음정으로 되돌렸습니다.',
      toastBassMonoSwitched: '베이스 정밀 조율을 위해 MONO 모드로 전환했습니다.',
      toastFreeResetPreDock: '창을 열기 전 기준 음정(0)으로 원복되었습니다.',
      toastFreeResetA3: '자유 커스텀이 초기 1현(A3)으로 초기화되었습니다.',
      toastPresetRestored: '프리셋 기본 현 수와 음정으로 원복되었습니다.',
      toastAllStringsReset: '모든 줄이 기본 음정으로 원복되었습니다.',
      toastEnteredFreeCustom: '크로매틱 해제 → 자유 커스텀 1현({note}) 진입',
      toastAddedString: '+ {num}번줄 {note} 추가 ({reason})',
      toastDirLeft: '‹ 좌측 끝 증감으로 전환 ({role})',
      toastDirRight: '우측 끝 › 증감으로 전환 ({role})',
      toastExitedFreeCustom: '자유 커스텀 종료 → 크로매틱 모드로 전환',
      toastClampedToLimit: '지원 음역 끝인 {note} ({hz} Hz)로 맞췄습니다.',
      toastLowHzLineTip: '55Hz 미만 초저음 현은 외부 라인·픽업 연결 시 훨씬 정확하게 수음됩니다.',
      toastBasicReset: 'Basic 설정이 초기화되었습니다.',
      toastProReset: 'Pro 설정이 초기화되었습니다 (악기·커스텀 프리셋은 유지됨).',
      toastCustomsReset: '커스텀 목록이 기본 2종 상태로 초기화되었습니다.',
      toastJsonLoaded: 'JSON 프리셋이 적용되었습니다.',
      toastInvalidJson: '유효하지 않은 JSON 형식입니다.',
      toastSavedAppliedCustom: '\'{name}\' 커스텀 프리셋으로 저장 및 적용됨',
      toastSavedCustom: '\'{name}\' 저장됨 (상단 완료 시 적용)',
      tipStrobeBands: '4단 전체 배음(1f–4f) 또는 5도 배음(3f)을 제외한 순수 옥타브 3단(1f·2f·4f) 표시',
      tipLowHzWarn: '55Hz 미만 초저음 현을 마이크로 수음할 때 외부 라인·픽업 권장 안내 표시',
      tipBasicLockTol: 'Basic 모드의 정조율(초록불) 허용 오차 기준',
      tipBasicNeedleSnap: '정조율 범위에 들어오면 바늘이 약 100ms 동안 0으로 부드럽게 흡착됩니다',
      tipBasicIdleNeedle: '음이 감지되지 않을 때도 중앙에 바늘을 표시합니다 (기본 꺼짐)',
      tipBasicGreenStr: '조율이 완료된 줄을 헤드스톡에서 녹색으로 표시합니다',
      tipProGreenStr: '조율이 완료된 현 버튼을 녹색으로 표시합니다 (기본 꺼짐)',
      tipCentPrec: 'Pro 메인 화면의 센트(¢) 표시 정밀도 (0.01¢는 LINE 외부 입력 시 활성화)',
      tipCentPrecMicLocked: '0.01¢ 정밀도는 외부 라인 · 픽업(LINE) 입력 연결 시 활성화됩니다',
      tipHudMuteToggle: '화면의 MIC / LINE 배지를 탭하여 입력 뮤트를 전환합니다',
      tipNoiseSuppLineOff: '외부 라인 · 픽업(LINE) 입력 사용 중에는 주변 소음 억제가 자동 바이패스됩니다',
      tipAddDir: '[−/+] 현 증감 버튼을 누를 때 줄이 붙고 빠지는 방향',
      tipResetStrAndTuning: '기본 현 수 및 음정으로 원복',
      tipProAdvActive: '기본값과 다른 고급 보정이 적용 중입니다',
      tipBasicAdvActive: '기본값과 다른 고급 설정이 적용 중입니다',
      tipDeckVol: '가이드 음 · 조작음 음량',
      tipProVol: '가이드 음 · 조작음 음량',
      tipBasicResetAll: '모든 줄 기본 음정 원복',
      tipSemiDown: '반음 내림 (-1 반음)',
      tipSemiUp: '반음 올림 (+1 반음)',
      tipPedRuler: '보이는 음을 탭하거나 좌우로 밀어서 조절',
      tipAudioRoute: '본체 내장 마이크 또는 연결된 외부 라인·USB 입력 선택',
      tipOpenPitchEdit: '선택 줄 및 전체 현 반음(♯/♭) 세부 편집 창 열기',
      tipPedalMaxLen: '세로 화면에서 페달 외곽 최대 길이 상한 (남는 길이는 하단 조작부에 배분)',
      tipScrMaxLen: '스트로브 창의 가로 대비 세로 최대 비율 (50%~최대 · 기본 75%)',
      tipStrobeAngle: '스트로브 표시 각도 (0°~360°, 15° 단위 · 기본 75°)',
      tipAboutApp: '앱 정보',
      tipNoiseSupp: '에어컨·선풍기·제습기 등 심한 주변 소음 환경에서는 강함을 선택하세요',
      tipProLockRange: '정조율 녹색 강조 표시 범위 (꺼짐 · ±0.1¢ ~ ±2.0¢)',
      tipBasicVol: '조작음 음량',
      tipShow12Bar: '크로매틱 12음 선택 바 표시 (음 탭 시 고정·재탭 시 해제)',
      tipChrAddStr: '크로매틱 해제 및 자유 커스텀 1현 진입',
      tipLcdNoStrobe: '클립 LCD 모델에서는 세그먼트 화면 특성상 스트로브 모드가 비활성화됩니다',
      tipOpenA4Cal: '탭하여 A4 정밀 보정 열기',
      tipSwitchToMono: '탭하여 MONO 정밀 모드로 전환',
      tipPickOctave: '탭하여 기준 옥타브(Oct 0~8) 바로 선택',
      tipFootswitch: '탭하여 입력 일시정지(MUTE) · 가이드 음 음소거 전환',
      tipOpenInputProf: '탭하여 입력 프로필(MIC / LINE) 열기',
      tipTapResume: '탭하여 튜닝 재개',
      tipFlipAddDir: '탭하여 현 증감 방향(‹ 좌측 / 우측 ›) 전환',
      tipBasicStrNum: '튜너 화면의 음이름 왼쪽에 줄 번호 표시 (기본 꺼짐)',
      tipA4_440: '표준 440.0 Hz',
      tipStompBay: '하단 메탈 MUTE 풋스위치 및 좌우 타공 스피커 그릴 표시',
      tipCFMarkers: '하프·가야금 등에서 C계열(C·C♭·C♯ 빨강) · F계열(F·F♭·F♯ 파랑) 현 마커 표시',
      tipA4_442: '합주 표준 442.0 Hz',
      tipBasicOctave: '헤드스톡 옆 줄 버튼에 옥타브 숫자 표시 (튜너 화면에는 항상 표시됨)',
      tipStrOrder: '현 슬롯 좌→우 배열 순서',
      tipSaveFreeCustom: '현재 자유 커스텀 구성을 새 커스텀 프리셋으로 저장',
      tipStrStepper: '현재 프리셋에서 현 수 일회용 증감 (1~49현)',
      ariaOpenA4Cal: 'A4 정밀 설정 열기',
      ariaBasicAcc: 'Basic 반음 표기 우선순위',
      ariaResetBasic: 'Basic 설정 초기화',
      ariaBasicNaming: 'Basic 음명 표기',
      ariaBasicLockTol: 'Basic 정조율 판정',
      ariaProAdvTabs: 'Pro 고급 설정 분류',
      ariaProVol: 'Pro 가이드 음 음량',
      ariaResetPro: 'Pro 설정 초기화',
      ariaSingleStrSemi: '개별 줄 반음 조절',
      ariaOpenAdv: '고급 설정 열기',
      ariaAdjustOctave: '기준 옥타브 조정',
      ariaClose: '닫기',
      ariaBack: '뒤로',
      ariaBackToList: '목록으로',
      ariaAuxScale: '보조 센트 눈금 방식',
      ariaStrobeAngle: '스트로브 표시 각도 (15도 단위)',
      ariaInstCategories: '악기 대분류',
      ariaOctDown: '옥타브 내림',
      ariaOctUp: '옥타브 올림',
      ariaDeckVolSlider: '외부 음량 슬라이더',
      ariaToggleMute: '음소거 전환',
      ariaPitchEditDock: '음정 편집 바',
      ariaPitchEditScope: '음정 편집 범위',
      ariaQuickSemi: '즉석 반음 내림·올림',
      ariaSimPitchOffset: '테스트 피치 오차',
      ariaToggleInputMute: '튜너 입력 일시정지(MUTE) 전환',
      ariaRemoveStr: '현 감소',
      ariaBasicVol: '효과음 음량'
    }
  };

  function resolveSupportedLangCode(rawTag) {
    if (!rawTag || typeof rawTag !== 'string') return null;
    const trimmed = rawTag.trim();
    if (!trimmed) return null;
    if (LOCALES[trimmed]) return trimmed;
    const lower = trimmed.toLowerCase();
    if (lower.startsWith('zh')) {
      if (lower.includes('hant') || lower.includes('tw') || lower.includes('hk') || lower.includes('mo')) {
        if (LOCALES['zh-Hant']) return 'zh-Hant';
      }
      if (LOCALES['zh-Hans']) return 'zh-Hans';
    }
    const base = lower.split(/[-_]/)[0];
    if (base === 'tl' && LOCALES.fil) return 'fil';
    const match = Object.keys(LOCALES).find(k => k.toLowerCase() === lower || k.toLowerCase() === base);
    return match || null;
  }

  function detectSystemLanguage() {
    try {
      const candidates = (Array.isArray(navigator.languages) && navigator.languages.length)
        ? navigator.languages
        : [navigator.language || navigator.userLanguage || ''];
      for (let i = 0; i < candidates.length; i++) {
        const hit = resolveSupportedLangCode(candidates[i]);
        if (hit) return hit;
      }
    } catch (e) {}
    return 'en';
  }

  const STATE_KEY = 'tuner110.state.v3';
  const CUSTOM_KEY = 'tuner110.customs.v3';
  const LEGACY_CUSTOM_KEY = 'tuner110.customs.v2';

  function loadCustoms() {
    try {
      const raw = JSON.parse(window.localStorage.getItem(CUSTOM_KEY) || 'null');
      if (Array.isArray(raw)) {
        return raw.map(cp => {
          const cleaned = Object.assign({}, cp);
          delete cleaned.a4;
          if (typeof cleaned.cfMarkers !== 'boolean') {
            cleaned.cfMarkers = (cleaned.id === 'gayageum25_std' || cleaned.id === 'custom_harp_cb');
          }
          return cleaned;
        });
      }
      const legacyRaw = JSON.parse(window.localStorage.getItem(LEGACY_CUSTOM_KEY) || 'null');
      if (Array.isArray(legacyRaw)) {
        const migrated = legacyRaw
          .filter(cp => cp && cp.id !== 'kalimba17_c_seq' && cp.id !== 'kalimba17_c_sym')
          .map(cp => {
            const cleaned = Object.assign({}, cp);
            delete cleaned.a4;
            if (typeof cleaned.cfMarkers !== 'boolean') {
              cleaned.cfMarkers = (cleaned.id === 'gayageum25_std' || cleaned.id === 'custom_harp_cb');
            }
            return cleaned;
          });
        window.localStorage.setItem(CUSTOM_KEY, JSON.stringify(migrated));
        return migrated;
      }
    } catch (e) {}
    return getDefaultCustomSeeds();
  }

  const state = {
    lang: detectSystemLanguage(),
    langUserSet: false,
    appMode: rootEl.dataset.mode || 'basic',
    basicModel: rootEl.dataset.basicModel || 'smart',
    basicNaming: 'english', // 'english' (C D E) | 'solfege' (Do Re Mi; Sol everywhere, So on Clip-LCD)
    basicAccMode: 'auto',   // 'auto' | 'sharp' | 'flat' — Basic accidental priority (no white-key enharmonics)
    basicLockPrecision: 'normal', // 'normal' (±3.0¢) | 'strict' (±1.5¢)
    basicNeedleSnap: true,  // ~100ms magnetic pull to 0¢ + thicker stroke when in tune (Default ON)
    basicIdleNeedle: false, // Show needle at center when no note is detected in Basic mode (Default OFF)
    basicGreenString: true, // Highlight tuned strings in green in Basic mode (Default ON)
    basicNeedleCent: 0,
    basicSnapWeight: 0,
    basicStrobe: false,
    basicShowOctave: false, // Optional octave subscript on string pills in Basic
    basicShowStrNum: false, // Optional string number next to tuner note in Basic (Default OFF)
    pitchEditOpen: false,   // Method 1 shared bottom Pitch Edit Dock
    pitchEditSnapshot: null,
    pitchEditStringsSnapshot: null,
    savingFromFreeCustom: false,
    showTestBar: false,
    clickSound: true,
    volume: 60,             // 0..100% Cap, Default 60%
    muted: false,
    prevVolume: 60,
    proAdvTab: 'dsp',

    background: rootEl.dataset.background || 'dark',
    backgroundUserSet: false,
    bodyColor: rootEl.dataset.body || 'black',
    screenTheme: rootEl.dataset.screen || 'cyan',
    screenUserSet: false,

    tuneMode: 'MONO',
    resolvedMode: 'MONO',

    basicPresetId: 'basic_gtr_3x3',
    proCategory: 'guitar',
    proInstId: 'gtr6',
    proTuningId: 'gtr6_std',
    dlgBrowseCat: 'chromatic',
    dlgBrowseInstId: 'pro_chromatic',
    proTuningExpanded: false, // Collapsed by default; remembers user toggle!
    lastProPreset: { cat: 'guitar', instId: 'gtr6', tuningId: 'gtr6_std' },
    proCatMemory: {},
    showChromaticBar: false,  // Chromatic 12-note bar visibility checkbox
    chromaticOctave: 4,       // Written octave shown in Chromatic 12-note bar (0..8)
    chrOctPopOpen: false,
    semitoneOffsets: {},
    globalSemitoneShifts: {},

    customPresets: loadCustoms(),
    editingCustomId: null,
    draftStrings: [],

    proA4: 440.0,
    naming: 'english',
    accMode: 'auto',
    whiteMode: 'off',
    proTranspose: 'C',        // 'C' | 'Bb' | 'Eb' | 'F'
    justThirdMarks: false,    // -13.7¢ (M3) & +15.6¢ (m3) ensemble guides
    inputProfile: 'mic',
    audioInputRoute: 'builtin',   // 'builtin' | 'external' (Safe default: always built-in mic!)
    noiseSuppression: 'standard', // 'standard' | 'strong'
    externalInputConnected: false,
    externalInputName: '',
    externalInputKey: '',
    rememberedExtDevices: {},     // { [deviceKey]: 'builtin' | 'external' }
    noiseGateDb: -66,
    basicLockLatched: false,
    proLockLatched: false,
    polyLockLatched: [false, false, false, false, false, false, false, false],
    lastLockTargetHz: 0,

    autoString: true,
    pitchEditFreeBaseMap: null,
    pitchEditFreeGlobalShift: 0,
    pitchEditGlobalSnapshot: null,
    selectedStrIdx: 0,
    inputSource: 'sim',
    droneOn: false,
    guideToneHz: 440.00,
    nativeEngineRunning: false,
    nativeSignalActive: false,
    nativeLastTrackTs: 0,
    nativeHasConfirmedNote: false,
    nativePendingTargetHz: 0,
    nativePendingHits: 0,
    nativePendingSeq: -1,
    nativeClarity: 0,
    strobeLiveAlpha: 1,
    nativeHarmonics: [null, null, null, null],
    nativeDisplayHarmCents: [0, 0, 0, 0],
    nativeBandAlpha: [1, 1, 1, 1],
    nativePolyStatus: [],
    nativePeakDbfs: -120,
    nativeClipped: false,
    simCent: -5.2,
    detectedFreq: 438.68,
    targetFreq: 440.00,
    detectedMidi: 69,
    centDiff: -5.2,
    displayCent: -5.2,
    polyCents: [-5.2, +2.4, -0.3, +4.8, -1.7, +0.9],

    // M1-A + S1 + P1 + P6 Integrated State
    pedScope: 'single',       // 'single' | 'all' (P1 All-String Up/Down scope!)
    maxStrobeDeg: 75,         // 0..360 in 15° steps (Default 75°)
    proLockRangeIdx: 0,       // Default OFF (0 = OFF, 1..6 = ±0.1¢..±2.0¢)
    proGreenString: false,    // Highlight tuned string buttons in green in Pro mode (Default OFF)
    proStringLockLatched: false,
    tunedStringsByPreset: {}, // { [presetKey]: { [strIdx]: true } }
    inTuneHoldSec: 0,
    inTuneHoldIdx: -1,
    proPedalMaxH: 780,        // 620..920 (920 = Fit to screen)
    proScreenRatio: 0.75,     // 0.50..1.45 (Default 0.75 = 75%, 1.45 = Max)
    proAuxScaleMode: 'off',   // 'off' | 'linear' | 'zoom' (U-3 Top S-5 Auxiliary Cent Scale)
    showStompBay: true,       // P-6 Footswitch + Twin Perforated Grilles (Default ON!)
    tunerMuted: false,        // Transient stomp input-pause & guide-tone mute state
    scrollPx: [0, 0, 0, 0],   // Arc-length constant pixel scroll!
    proStrobeBands: '4band',  // '4band' (1f·2f·3f·4f) | '3oct' (1f·2f·4f pure octaves)
    stringOrder: 'lowFirst',  // 'lowFirst' | 'numFirst'
    addDirection: 'low',      // 'low' | 'high'
    proCentPrecision: '0.1',  // '1' | '0.1' | '0.01' (0.01¢ locked on MIC, unlocked on LINE)
    proReadoutCent: -5.2,
    proCentSmoothed: -5.2,
    lastProReadoutTs: 0,
    showCFMarkers: false,     // Default OFF on Guitar; synced ON on Harp & Custom Gayageum
    showLowHzWarn: true,

    liveCustomActive: false,
    liveCustomStrings: [],
    liveOriginPreset: null,
    liveLowExtCount: 0,
    liveHighExtCount: 0,
    liveRemovedLow: [],
    liveRemovedHigh: [],

    // Preset Dialog Draft State & Language Modal Toggle
    dlgDraftCat: 'guitar',
    dlgDraftInstId: 'gtr6',
    dlgDraftTuningId: 'gtr6_std',
    dlgConfirmReset: false,
    showLangInEnglish: false,

    phases: [0, 0, 0, 0],
    basicSubView: 'main',
    proSubView: 'main',
    autoZeroTimer: null
  };

  try {
    const s = JSON.parse(window.localStorage.getItem(STATE_KEY) || 'null');
    if (s && typeof s === 'object') {
      if (typeof s.langUserSet === 'boolean') state.langUserSet = s.langUserSet;
      if (s.lang && LOCALES[s.lang]) {
        state.lang = s.lang;
      } else {
        state.lang = detectSystemLanguage();
      }
      if (['english', 'solfege'].includes(s.basicNaming)) state.basicNaming = s.basicNaming;
      if (['auto', 'sharp', 'flat'].includes(s.basicAccMode)) state.basicAccMode = s.basicAccMode;
      if (['normal', 'strict'].includes(s.basicLockPrecision)) state.basicLockPrecision = s.basicLockPrecision;
      if (typeof s.basicStrobe === 'boolean') state.basicStrobe = s.basicStrobe;
      if (typeof s.basicShowOctave === 'boolean') state.basicShowOctave = s.basicShowOctave;
      if (typeof s.basicShowStrNum === 'boolean') state.basicShowStrNum = s.basicShowStrNum;
      if (typeof s.showTestBar === 'boolean') state.showTestBar = s.showTestBar;
      if (typeof s.clickSound === 'boolean') state.clickSound = s.clickSound;
      if (typeof s.volume === 'number') state.volume = Math.min(100, Math.max(0, s.volume));
      if (typeof s.muted === 'boolean') state.muted = s.muted;
      if (typeof s.prevVolume === 'number' && s.prevVolume > 0) state.prevVolume = Math.min(100, Math.max(1, s.prevVolume));
      if (typeof s.proA4 === 'number') state.proA4 = Math.min(490, Math.max(390, s.proA4));
      if (s.naming && NOTE_SYSTEMS[s.naming]) state.naming = s.naming;
      if (s.accMode) state.accMode = s.accMode;
      if (s.whiteMode) state.whiteMode = s.whiteMode;
      if (s.proTranspose && TRANSPOSE_SEMI[s.proTranspose] !== undefined) state.proTranspose = s.proTranspose;
      if (['off', 'linear', 'zoom'].includes(s.proAuxScaleMode)) state.proAuxScaleMode = s.proAuxScaleMode;
      if (typeof s.justThirdMarksV3 === 'boolean') state.justThirdMarks = s.justThirdMarksV3;
      if (typeof s.showChromaticBar === 'boolean') state.showChromaticBar = s.showChromaticBar;
      if (typeof s.chromaticOctave === 'number') state.chromaticOctave = Math.max(0, Math.min(8, s.chromaticOctave));
      if (s.basicPresetId) state.basicPresetId = s.basicPresetId;
      if (s.proCategory) state.proCategory = s.proCategory;
      if (s.proInstId) state.proInstId = s.proInstId;
      if (s.proTuningId) state.proTuningId = s.proTuningId;
      if (state.proInstId === 'pro_free_custom') {
        const fb = (s.lastProPreset && s.lastProPreset.instId && s.lastProPreset.instId !== 'pro_free_custom')
          ? s.lastProPreset
          : { cat: 'guitar', instId: 'gtr6', tuningId: 'gtr6_std' };
        state.proCategory = fb.cat;
        state.proInstId = fb.instId;
        state.proTuningId = fb.tuningId;
      }
      if (state.proInstId === 'kalimba17_c_sym' || state.proInstId === 'kalimba17_c_seq') {
        const wasSeq = (state.proInstId === 'kalimba17_c_seq');
        state.proCategory = 'idiophone';
        state.proInstId = 'kalimba17';
        state.proTuningId = wasSeq ? 'kal17_c_seq' : 'kal17_c_sym';
      }
      if (typeof s.proTuningExpanded === 'boolean') state.proTuningExpanded = s.proTuningExpanded;
      if (s.lastProPreset && s.lastProPreset.instId) state.lastProPreset = s.lastProPreset;
      if (s.proCatMemory && typeof s.proCatMemory === 'object') state.proCatMemory = s.proCatMemory;
      if (s.backgroundUserSet) state.backgroundUserSet = true;
      if (s.screenUserSet) state.screenUserSet = true;
      state.tuneMode = (s.tuneMode === 'POLY') ? 'POLY' : 'MONO';
      if (typeof s.maxStrobeDegV3 === 'number') state.maxStrobeDeg = Math.max(0, Math.min(360, Math.round(s.maxStrobeDegV3 / 15) * 15));
      if (typeof s.basicNeedleSnap === 'boolean') state.basicNeedleSnap = s.basicNeedleSnap;
      if (typeof s.basicIdleNeedle === 'boolean') state.basicIdleNeedle = s.basicIdleNeedle;
      if (typeof s.basicGreenString === 'boolean') state.basicGreenString = s.basicGreenString;
      if (typeof s.proGreenString === 'boolean') state.proGreenString = s.proGreenString;
      if (typeof s.proLockRangeV5 === 'number') {
        state.proLockRangeIdx = Math.max(0, Math.min(6, Math.round(s.proLockRangeV5)));
      }
      if (typeof s.proPedalMaxH === 'number') state.proPedalMaxH = Math.max(620, Math.min(920, Math.round(s.proPedalMaxH / 20) * 20));
      if (typeof s.proScreenRatioV3 === 'number') state.proScreenRatio = Math.max(0.50, Math.min(1.45, Math.round(s.proScreenRatioV3 * 20) / 20));
      if (typeof s.showStompBay === 'boolean') state.showStompBay = s.showStompBay;
      if (['4band', '3oct'].includes(s.proStrobeBands)) state.proStrobeBands = s.proStrobeBands;
      if (['lowFirst', 'numFirst'].includes(s.stringOrder)) state.stringOrder = s.stringOrder;
      if (['low', 'high'].includes(s.addDirection)) state.addDirection = s.addDirection;
      if (['1', '0.1', '0.01'].includes(s.proCentPrecision)) state.proCentPrecision = s.proCentPrecision;
      if (typeof s.showCFMarkersV2 === 'boolean') {
        state.showCFMarkers = s.showCFMarkersV2;
      } else {
        const bootInst = [...PRO_INSTRUMENTS, ...state.customPresets.map(cp => ({ id: cp.id, cfMarkers: Boolean(cp.cfMarkers), tunings: [] }))].find(i => i.id === state.proInstId);
        const bootTu = bootInst && Array.isArray(bootInst.tunings) ? bootInst.tunings.find(x => x.id === state.proTuningId) : null;
        state.showCFMarkers = Boolean((bootTu && bootTu.cfMarkers) || (bootInst && bootInst.cfMarkers));
      }
      if (['mic', 'pickup'].includes(s.inputProfile)) state.inputProfile = s.inputProfile;
      if (['standard', 'strong'].includes(s.noiseSuppression)) state.noiseSuppression = s.noiseSuppression;
      if (s.rememberedExtDevices && typeof s.rememberedExtDevices === 'object') {
        state.rememberedExtDevices = s.rememberedExtDevices;
      }
      if (typeof s.noiseGateDbV5 === 'number') state.noiseGateDb = Math.max(-75, Math.min(-25, Math.round(s.noiseGateDbV5)));
      if (typeof s.showLowHzWarn === 'boolean') state.showLowHzWarn = s.showLowHzWarn;
      if (typeof s.showLangInEnglish === 'boolean') state.showLangInEnglish = s.showLangInEnglish;
    }
  } catch (e) {}

  // Enforce LCD Strobe exclusion & Enharmonic Option A (auto disables all white-key enharmonics!)
  function enforceStateInvariants() {
    if (state.accMode === 'auto') {
      state.whiteMode = 'off';
    } else if (state.accMode === 'sharp' && state.whiteMode === 'flat_cb_fb') {
      state.whiteMode = 'off';
    } else if (state.accMode === 'flat' && state.whiteMode === 'sharp_es_bs') {
      state.whiteMode = 'off';
    }
  }

  function saveState() {
    try {
      const isFree = (state.proInstId === 'pro_free_custom');
      const persistedTarget = isFree
        ? ((state.lastProPreset && state.lastProPreset.instId && state.lastProPreset.instId !== 'pro_free_custom')
          ? state.lastProPreset
          : { cat: 'guitar', instId: 'gtr6', tuningId: 'gtr6_std' })
        : { cat: state.proCategory, instId: state.proInstId, tuningId: state.proTuningId };
      const safeCatMem = Object.assign({}, state.proCatMemory || {});
      if (safeCatMem.chromatic && safeCatMem.chromatic.instId === 'pro_free_custom') {
        safeCatMem.chromatic = { instId: 'pro_chromatic', tuningId: 'pro_chr_all' };
      }
      window.localStorage.setItem(STATE_KEY, JSON.stringify({
        lang: state.lang,
        langUserSet: state.langUserSet,
        appMode: state.appMode,
        basicModel: state.basicModel,
        basicNaming: state.basicNaming,
        basicAccMode: state.basicAccMode,
        basicLockPrecision: state.basicLockPrecision,
        basicStrobe: state.basicStrobe,
        basicShowOctave: state.basicShowOctave,
        basicShowStrNum: state.basicShowStrNum,
        showTestBar: state.showTestBar,
        clickSound: state.clickSound,
        volume: state.volume,
        muted: state.muted,
        prevVolume: state.prevVolume,
        background: state.background,
        backgroundUserSet: state.backgroundUserSet,
        bodyColor: state.bodyColor,
        screenTheme: state.screenTheme,
        screenUserSet: state.screenUserSet,
        basicPresetId: state.basicPresetId,
        proCategory: persistedTarget.cat,
        proInstId: persistedTarget.instId,
        proTuningId: persistedTarget.tuningId,
        proTuningExpanded: state.proTuningExpanded,
        lastProPreset: state.lastProPreset,
        proCatMemory: safeCatMem,
        showChromaticBar: state.showChromaticBar,
        chromaticOctave: state.chromaticOctave,
        proA4: state.proA4,
        naming: state.naming,
        accMode: state.accMode,
        whiteMode: state.whiteMode,
        tuneMode: state.tuneMode,
        proTranspose: state.proTranspose,
        proAuxScaleMode: state.proAuxScaleMode,
        justThirdMarksV3: state.justThirdMarks,
        basicNeedleSnap: state.basicNeedleSnap,
        basicIdleNeedle: state.basicIdleNeedle,
        basicGreenString: state.basicGreenString,
        proGreenString: state.proGreenString,
        maxStrobeDegV3: state.maxStrobeDeg,
        proLockRangeV5: state.proLockRangeIdx,
        proPedalMaxH: state.proPedalMaxH,
        proScreenRatioV3: state.proScreenRatio,
        showStompBay: state.showStompBay,
        proStrobeBands: state.proStrobeBands,
        stringOrder: state.stringOrder,
        addDirection: state.addDirection,
        proCentPrecision: state.proCentPrecision,
        inputProfile: state.inputProfile,
        noiseSuppression: state.noiseSuppression,
        rememberedExtDevices: state.rememberedExtDevices,
        noiseGateDbV5: state.noiseGateDb,
        showCFMarkersV2: state.showCFMarkers,
        showLowHzWarn: state.showLowHzWarn,
        showLangInEnglish: state.showLangInEnglish
      }));
    } catch (e) {}
  }

  let saveStateTimer = null;
  function scheduleSaveState() {
    if (saveStateTimer !== null) return;
    saveStateTimer = setTimeout(() => {
      saveStateTimer = null;
      saveState();
    }, 180);
  }
  function flushSaveState() {
    if (saveStateTimer !== null) {
      clearTimeout(saveStateTimer);
      saveStateTimer = null;
      saveState();
    }
  }
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'hidden') flushSaveState();
  });
  window.addEventListener('pagehide', flushSaveState);

  function t(k, vars) {
    const dict = LOCALES[state.lang] || LOCALES.en;
    let str = (dict && dict[k] !== undefined) ? dict[k] : (LOCALES.en[k] !== undefined ? LOCALES.en[k] : k);
    if (vars && typeof str === 'string') {
      Object.keys(vars).forEach(vk => {
        str = str.split('{' + vk + '}').join(String(vars[vk]));
      });
    }
    return str;
  }

  function tPresetName(obj, fieldBase = 'name') {
    if (!obj) return '';
    const dict = LOCALES[state.lang];
    if (dict) {
      const map = (fieldBase === 'pop') ? dict.presetPopNames : dict.presetNames;
      if (map && obj.id && map[obj.id]) return map[obj.id];
    }
    if (state.lang === 'en') {
      return obj[fieldBase + 'En'] || obj[fieldBase] || '';
    }
    if (state.lang === 'ko') {
      const koVal = obj[fieldBase + 'Ko'];
      if (koVal) return koVal;
    }
    return obj[fieldBase + 'En'] || obj[fieldBase] || '';
  }

  window.registerTuner110Locales = function (payload) {
    if (!payload || !payload.locales) return;
    Object.entries(payload.locales).forEach(([k, v]) => {
      LOCALES[k] = Object.assign({}, LOCALES.en, v);
      const btn = document.querySelector(`#languageList [data-language="${k}"]`);
      if (btn) btn.disabled = false;
    });
    if (!state.langUserSet) {
      const sysHit = detectSystemLanguage();
      if (sysHit && LOCALES[sysHit] && sysHit !== state.lang) {
        state.lang = sysHit;
      }
    }
  };
  if (window.TUNER110_EXTRA_LOCALES && typeof window.TUNER110_EXTRA_LOCALES === 'object') {
    window.registerTuner110Locales({ locales: window.TUNER110_EXTRA_LOCALES });
  }

  // ======================================================================
  // 5. Pitch, Notation & Smart String Extension Helpers
  // ======================================================================
  function formatNotationBadgeText(notObj) {
    const code = encodeNotationCode(notObj);
    if (code === 'flat_cb_fb') return t('notBadgeFlatWhite');
    if (code === 'sharp_es_bs') return t('notBadgeSharpWhite');
    if (code === 'flat') return t('notBadgeFlat');
    if (code === 'sharp') return t('notBadgeSharp');
    return t('notBadgeDefault');
  }

  function getLiveOriginBaseStrings() {
    const all = getAllProInstruments();
    const originInstId = (state.liveOriginPreset && state.liveOriginPreset.instId) || state.proInstId;
    const originTuId = (state.liveOriginPreset && state.liveOriginPreset.tuningId) || state.proTuningId;
    const inst = all.find(i => i.id === originInstId);
    if (!inst) return { isFreeCustom: false, strings: [] };
    const tu = inst.tunings.find(x => x.id === originTuId) || inst.tunings[0];
    return {
      isFreeCustom: Boolean(inst.isFreeCustom),
      strings: tu && Array.isArray(tu.strings) ? tu.strings : []
    };
  }

  function inferSmartAddedMidi(stringsLowToHigh, direction) {
    if (!stringsLowToHigh.length) {
      return { midi: 57, reason: t('extReasonBaseA3') };
    }
    const midisAsc = stringsLowToHigh.map(s => s.midi).slice().sort((a, b) => a - b);
    const lowestM = midisAsc[0];
    const highestM = midisAsc[midisAsc.length - 1];
    const originTuId = state.liveOriginPreset && state.liveOriginPreset.tuningId;
    const extRule = originTuId && CANONICAL_EXT_QUEUES[originTuId];
    const originBase = getLiveOriginBaseStrings();
    const baseMidis = originBase.strings.map(s => s.midi);
    const baseLowestM = baseMidis.length ? Math.min(...baseMidis) : lowestM;
    const baseHighestM = baseMidis.length ? Math.max(...baseMidis) : highestM;

    if (direction === 'low') {
      if (extRule && lowestM <= baseLowestM) {
        const cand = extRule.low.find(m => m < lowestM);
        if (cand !== undefined) {
          return { midi: Math.max(12, cand), reason: t('extReasonStdLow') };
        }
      }
      if (midisAsc.length >= 4) {
        const steps = [];
        for (let i = 1; i < midisAsc.length; i++) steps.push(midisAsc[i] - midisAsc[i - 1]);
        if (steps.every(st => st >= 1 && st <= 3)) {
          for (let root = 0; root < 12; root++) {
            const fits = midisAsc.every(m => DIATONIC_MAJOR_PCS.includes((((m - root) % 12) + 12) % 12));
            if (fits) {
              for (let d = 1; d <= 3; d++) {
                const nextM = lowestM - d;
                if (DIATONIC_MAJOR_PCS.includes((((nextM - root) % 12) + 12) % 12)) {
                  return { midi: Math.max(12, nextM), reason: t('extReasonDiatonicLow') };
                }
              }
            }
          }
        }
      }
      if (midisAsc.length >= 2) {
        const gaps = [];
        for (let i = 1; i < midisAsc.length; i++) gaps.push(midisAsc[i] - midisAsc[i - 1]);
        const lowBoundaryGap = gaps[0];
        const counts = new Map();
        let modeGap = lowBoundaryGap, bestCnt = 0;
        gaps.forEach(g => {
          if (g <= 0) return;
          const c = (counts.get(g) || 0) + 1;
          counts.set(g, c);
          if (c > bestCnt) { bestCnt = c; modeGap = g; }
        });
        const step = Math.max(1, Math.min(12, (gaps.length >= 3 && bestCnt >= 2 ? modeGap : lowBoundaryGap) || 5));
        return { midi: Math.max(12, lowestM - step), reason: t('extReasonIntervalLow', { step }) };
      }
      return { midi: Math.max(12, lowestM - 5), reason: t('extReasonFourthLow') };
    } else {
      if (extRule && highestM >= baseHighestM) {
        const cand = extRule.high.find(m => m > highestM);
        if (cand !== undefined) {
          return { midi: Math.min(108, cand), reason: t('extReasonStdHigh') };
        }
      }
      if (midisAsc.length >= 4) {
        const steps = [];
        for (let i = 1; i < midisAsc.length; i++) steps.push(midisAsc[i] - midisAsc[i - 1]);
        if (steps.every(st => st >= 1 && st <= 3)) {
          for (let root = 0; root < 12; root++) {
            const fits = midisAsc.every(m => DIATONIC_MAJOR_PCS.includes((((m - root) % 12) + 12) % 12));
            if (fits) {
              for (let d = 1; d <= 3; d++) {
                const nextM = highestM + d;
                if (DIATONIC_MAJOR_PCS.includes((((nextM - root) % 12) + 12) % 12)) {
                  return { midi: Math.min(108, nextM), reason: t('extReasonDiatonicHigh') };
                }
              }
            }
          }
        }
      }
      if (midisAsc.length >= 2) {
        const hiGap = Math.max(1, Math.min(12, (midisAsc[midisAsc.length - 1] - midisAsc[midisAsc.length - 2]) || 5));
        return { midi: Math.min(108, highestM + hiGap), reason: t('extReasonIntervalHigh', { step: hiGap }) };
      }
      return { midi: Math.min(108, highestM + 5), reason: t('extReasonFourthHigh') };
    }
  }

  function getAllProInstruments() {
    const seedDefaults = getDefaultCustomSeeds();
    const customs = state.customPresets.map(cp => {
      const polyOk = cp.strings.length >= 2 && cp.strings.length <= 8;
      const notObj = cp.notation || { acc: 'auto', white: 'off' };
      const badge = formatNotationBadgeText(notObj);
      const isSymKalimba = (cp.layout === 'kalimba_sym' || cp.id === 'kalimba17_c_sym');
      const cfOn = Boolean(cp.cfMarkers);
      const seedRef = seedDefaults.find(sd => sd.id === cp.id);
      const unmodifiedSeed = seedRef && (cp.name === seedRef.name || cp.name === seedRef.nameEn || cp.name === seedRef.nameKo);
      const subLabel = t('customTuningSub', { count: cp.strings.length, badge });
      return {
        id: cp.id,
        cat: 'custom',
        isCustom: true,
        cfMarkers: cfOn,
        layout: isSymKalimba ? 'kalimba_sym' : 'standard',
        name: cp.name,
        nameEn: unmodifiedSeed ? seedRef.nameEn : (cp.nameEn || cp.name),
        nameKo: unmodifiedSeed ? seedRef.nameKo : (cp.nameKo || cp.name),
        tunings: [{
          id: cp.id + '_t',
          cfMarkers: cfOn,
          layout: isSymKalimba ? 'kalimba_sym' : 'standard',
          name: subLabel,
          nameEn: subLabel,
          nameKo: subLabel,
          poly: polyOk,
          notation: notObj,
          strings: cp.strings
        }]
      };
    });
    return [...PRO_INSTRUMENTS, ...customs];
  }

  function syncNotationFromProTuning(tuningObj, instObj = null) {
    const rec = (tuningObj && tuningObj.notation) ? tuningObj.notation : { acc: 'auto', white: 'off' };
    state.accMode = rec.acc || 'auto';
    state.whiteMode = rec.white || 'off';
    state.showCFMarkers = Boolean((tuningObj && tuningObj.cfMarkers) || (instObj && instObj.cfMarkers));
    enforceStateInvariants();
  }

  function getCFMarkerClass(midi, alias = '') {
    if (alias && alias.trim()) {
      const ch = alias.trim().charAt(0).toUpperCase();
      if (ch === 'C') return ' is-harp-c';
      if (ch === 'F') return ' is-harp-f';
    }
    const rounded = Math.round(midi);
    const pc = ((rounded % 12) + 12) % 12;
    const enSys = NOTE_SYSTEMS.english;
    let enName = '';
    if (state.whiteMode === 'flat_cb_fb' && enSys.wFlat[pc]) {
      enName = enSys.wFlat[pc].n;
    } else if (state.whiteMode === 'sharp_es_bs' && enSys.wSharp[pc]) {
      enName = enSys.wSharp[pc].n;
    } else if (enSys.nat[pc] !== undefined) {
      enName = enSys.nat[pc];
    } else {
      const accMap = enSys[state.accMode] || enSys.auto;
      enName = accMap[pc] || STD_EN_NOTES[pc];
    }
    if (enName.charAt(0) === 'C') return ' is-harp-c';
    if (enName.charAt(0) === 'F') return ' is-harp-f';
    return '';
  }

  const PRO_LOCK_STEPS = [0, 0.1, 0.2, 0.5, 1.0, 1.5, 2.0];

  function getBasicLockThresholdCents() {
    return state.basicLockPrecision === 'strict' ? 1.5 : 3.0;
  }

  function getProLockThresholdCents() {
    const idx = Math.max(0, Math.min(PRO_LOCK_STEPS.length - 1, state.proLockRangeIdx));
    return PRO_LOCK_STEPS[idx];
  }

  function mapProAuxCentFraction(cent) {
    const c = Math.max(-50, Math.min(50, cent));
    if (state.proAuxScaleMode === 'zoom') {
      return Math.atan(c / 14) / Math.atan(50 / 14);
    }
    return c / 50;
  }

  function formatProLockRangeLabel() {
    const val = getProLockThresholdCents();
    if (val <= 0) return t('lblOffUpper');
    return `±${val.toFixed(1)}¢`;
  }

  function isExternalLineProfileActive() {
    const usingExternal = Boolean(state.externalInputConnected && state.audioInputRoute === 'external');
    return (state.appMode === 'basic') ? usingExternal : (usingExternal || state.inputProfile === 'pickup');
  }

  function getEffectiveProCentPrecision() {
    if (state.proCentPrecision === '0.01' && !isExternalLineProfileActive()) {
      return '0.1';
    }
    return ['1', '0.1', '0.01'].includes(state.proCentPrecision) ? state.proCentPrecision : '0.1';
  }

  function formatProCentText(centVal) {
    const effPrec = getEffectiveProCentPrecision();
    const digits = effPrec === '0.01' ? 2 : (effPrec === '1' ? 0 : 1);
    const eps = digits === 2 ? 0.005 : (digits === 0 ? 0.5 : 0.05);
    const clean = Math.abs(centVal) < eps ? 0 : centVal;
    const sign = clean > 0 ? '+' : '';
    return { text: `${sign}${clean.toFixed(digits)}¢`, clean };
  }

  function isActivePresetAscSeq() {
    const all = getAllProInstruments();
    const origInstId = (state.liveCustomActive && state.liveOriginPreset && state.liveOriginPreset.instId)
      ? state.liveOriginPreset.instId
      : state.proInstId;
    const origTuId = (state.liveCustomActive && state.liveOriginPreset && state.liveOriginPreset.tuningId)
      ? state.liveOriginPreset.tuningId
      : state.proTuningId;
    const inst = all.find(i => i.id === origInstId);
    const tu = inst && inst.tunings ? (inst.tunings.find(x => x.id === origTuId) || inst.tunings[0]) : null;
    if (!tu || tu.layout === 'kalimba_sym' || (inst && inst.layout === 'kalimba_sym')) return false;
    const bs = tu.strings || [];
    return bs.length > 1 && bs[0].num < bs[bs.length - 1].num;
  }

  function getProVisualAddSide() {
    if (isActivePresetAscSeq()) {
      // Ascending 1..N idiophones have #1 on left and #N (highest index) on right
      return state.addDirection === 'low' ? 'right' : 'left';
    }
    return (state.stringOrder === 'numFirst')
      ? (state.addDirection === 'high' ? 'left' : 'right')
      : (state.addDirection === 'low' ? 'left' : 'right');
  }

  function getProAddDirRoleText(stringsArr) {
    const arr = Array.isArray(stringsArr) ? stringsArr : [];
    const maxNum = arr.reduce((m, item) => Math.max(m, item.num || 0), arr.length);
    if (state.addDirection === 'low') {
      if (maxNum >= 2) {
        return t('addRoleLastMax', { max: maxNum });
      }
      return t('addRoleLastPlus');
    }
    return t('addRoleFirst');
  }

  function applyProDisplayOrder(rawStrings, presetKey, layoutMode = 'standard', isFreeCustom = false) {
    if (!rawStrings || rawStrings.length <= 1) return rawStrings || [];
    if (layoutMode === 'kalimba_sym') {
      return rawStrings;
    }
    const arr = rawStrings.slice();
    if (state.stringOrder === 'numFirst') {
      return arr.sort((a, b) => a.num - b.num);
    }
    if (isFreeCustom) {
      return arr.sort((a, b) => b.num - a.num);
    }
    return arr;
  }

  function escapeMarkup(value) {
    return String(value).replace(/[&<>"']/g, ch => ({
      '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'
    })[ch]);
  }

  function setProStringOrder(order) {
    if (order === state.stringOrder) return;
    const before = getActivePresetInfo();
    const selected = before.strings[state.selectedStrIdx];
    state.stringOrder = order;
    const after = getActivePresetInfo();
    const oldIndexes = after.strings.map(str => before.strings.indexOf(str));
    const prefix = before.presetKey + ':';
    const offsets = before.strings.map((_, i) => state.semitoneOffsets[prefix + i]);
    oldIndexes.forEach((oldIdx, i) => {
      const key = prefix + i;
      if (offsets[oldIdx]) state.semitoneOffsets[key] = offsets[oldIdx];
      else delete state.semitoneOffsets[key];
    });
    if (oldIndexes.length > 0) {
      const polyCents = state.polyCents;
      state.polyCents = oldIndexes.map(i => polyCents[i] ?? 0);
    }
    state.selectedStrIdx = Math.max(0, after.strings.indexOf(selected));
  }

  function ensureFreeCustomMutableStrings() {
    if (!state.liveCustomActive || !state.liveCustomStrings.length) {
      const all = getAllProInstruments();
      const curInst = all.find(i => i.id === state.proInstId);
      const curTu = curInst && curInst.tunings ? curInst.tunings[0] : null;
      const seed = (curTu && curTu.strings && curTu.strings.length)
        ? curTu.strings
        : [{ num: 1, midi: 57, centsOffset: 0, alias: '' }];
      state.liveOriginPreset = { cat: 'chromatic', instId: 'pro_free_custom', tuningId: 'pro_free_1str' };
      state.liveCustomStrings = seed.map(st => ({
        num: st.num,
        midi: st.midi,
        centsOffset: st.centsOffset || 0,
        alias: st.alias || ''
      }));
      state.liveCustomActive = true;
    }
    resetPresetSemitoneShifts('pro_free_1str', 50);
    resetPresetSemitoneShifts('pro_live_custom', 50);
  }

  function getActivePresetInfo() {
    if (state.appMode === 'basic') {
      const bp = BASIC_PRESETS.find(p => p.id === state.basicPresetId) || BASIC_PRESETS[1];
      return {
        presetKey: bp.id,
        instName: tPresetName(bp, 'name'),
        lcdMode: bp.lcdMode || 'CHROMATIC',
        tuneName: 'Standard',
        headstock: bp.headstock,
        polyAllowed: bp.polyAllowed,
        strings: bp.strings
      };
    }

    const all = getAllProInstruments();
    let inst = all.find(i => i.id === state.proInstId);
    if (!inst) {
      inst = PRO_INSTRUMENTS.find(i => i.id === 'gtr6') || PRO_INSTRUMENTS[0];
      state.proCategory = inst.cat;
      state.proInstId = inst.id;
      state.proTuningId = inst.tunings[0].id;
    }
    const tu = inst.tunings.find(x => x.id === state.proTuningId) || inst.tunings[0];
    const isChr = (inst.id === 'pro_chromatic' || tu.strings.length === 0);
    const isFreeCustom = Boolean(inst.isFreeCustom);
    const hasStrOverride = (!isChr && state.liveCustomActive && state.liveCustomStrings.length > 0);
    const rawStrings = hasStrOverride ? state.liveCustomStrings : tu.strings;
    const pKey = hasStrOverride ? 'pro_live_custom' : tu.id;
    const layoutMode = (!hasStrOverride && (tu.layout === 'kalimba_sym' || inst.layout === 'kalimba_sym')) ? 'kalimba_sym' : 'standard';
    const ordered = applyProDisplayOrder(rawStrings, pKey, layoutMode, isFreeCustom);
    const proPolyOk = ordered.length >= 2 && ordered.length <= 8;

    return {
      presetKey: pKey,
      baseTuningId: tu.id,
      layout: layoutMode,
      instName: isFreeCustom
        ? t('lblFreeCustom')
        : tPresetName(inst, 'name'),
      tuneName: isFreeCustom
        ? t('fmtCountStrLong', { count: ordered.length })
        : (inst.isCustom ? '' : tPresetName(tu, 'name')),
      headstock: 'none',
      polyAllowed: proPolyOk,
      strings: ordered,
      isCustom: Boolean(inst.isCustom),
      isFreeCustom,
      isLiveCustom: hasStrOverride,
      customId: inst.id
    };
  }

  function getStringSemitoneShift(presetKey, idx) {
    return state.semitoneOffsets[`${presetKey}:${idx}`] || 0;
  }

  function getSemitoneBoundsForString(presetKey, baseMidi) {
    const isBasicPreset = (state.appMode === 'basic') || String(presetKey || '').startsWith('basic_');
    const m = typeof baseMidi === 'number' ? baseMidi : 60;
    const minByMidi = 12 - m;  // C0 (16.35 Hz)
    const maxByMidi = 108 - m; // C8 (4186.01 Hz)
    if (isBasicPreset) {
      return {
        min: Math.max(-12, minByMidi),
        max: Math.min(12, maxByMidi)
      };
    }
    return { min: minByMidi, max: maxByMidi };
  }

  function setStringSemitoneShiftAbs(presetKey, idx, nextShift, baseMidiOverride = null) {
    let baseMidi = baseMidiOverride;
    if (typeof baseMidi !== 'number') {
      const info = getActivePresetInfo();
      if (info && info.presetKey === presetKey && info.strings[idx]) {
        baseMidi = info.strings[idx].midi;
      }
    }
    const bounds = getSemitoneBoundsForString(presetKey, typeof baseMidi === 'number' ? baseMidi : 60);
    const clamped = Math.max(bounds.min, Math.min(bounds.max, Math.round(nextShift)));
    const key = `${presetKey}:${idx}`;
    const prevVal = state.semitoneOffsets[key] || 0;
    if (clamped === 0) delete state.semitoneOffsets[key];
    else state.semitoneOffsets[key] = clamped;
    if (clamped !== prevVal && state.tunedStringsByPreset[presetKey]) {
      delete state.tunedStringsByPreset[presetKey][idx];
      lastTunedDomSig = '';
    }
    scheduleSaveState();
    return clamped;
  }

  function hasAnySemitoneShift(presetKey, count) {
    for (let i = 0; i < count; i++) {
      if (getStringSemitoneShift(presetKey, i) !== 0) return true;
    }
    return false;
  }

  function getPresetGlobalShift(presetKey) {
    return (state.globalSemitoneShifts && state.globalSemitoneShifts[presetKey]) || 0;
  }

  function setPresetGlobalShift(presetKey, val) {
    if (!state.globalSemitoneShifts) state.globalSemitoneShifts = {};
    const rounded = Math.round(val) || 0;
    if (rounded === 0) delete state.globalSemitoneShifts[presetKey];
    else state.globalSemitoneShifts[presetKey] = rounded;
  }

  function resetPresetSemitoneShifts(presetKey, count) {
    for (let i = 0; i < count; i++) delete state.semitoneOffsets[`${presetKey}:${i}`];
    if (state.globalSemitoneShifts) delete state.globalSemitoneShifts[presetKey];
    saveState();
  }

  function getSemitoneHeatmapVars(shift) {
    if (!shift) return '';
    const mag = Math.min(6, Math.abs(shift));
    const ratio = mag / 6;
    if (shift > 0) {
      const hue = Math.round(38 - ratio * 30);
      const alphaBg = (0.20 + ratio * 0.44).toFixed(2);
      const alphaBd = (0.48 + ratio * 0.46).toFixed(2);
      return `--str-bg: hsla(${hue}, 92%, 50%, ${alphaBg}); --str-border: hsla(${hue}, 95%, 60%, ${alphaBd}); --str-ink: #fff7ed;`;
    } else {
      const hue = Math.round(196 + ratio * 52);
      const alphaBg = (0.20 + ratio * 0.46).toFixed(2);
      const alphaBd = (0.48 + ratio * 0.46).toFixed(2);
      return `--str-bg: hsla(${hue}, 88%, 54%, ${alphaBg}); --str-border: hsla(${hue}, 92%, 64%, ${alphaBd}); --str-ink: #f0f9ff;`;
    }
  }

  function getEffectiveA4() {
    return state.appMode === 'basic' ? 440.0 : state.proA4;
  }

  function midiToFreq(midi, a4, cents = 0) {
    return a4 * Math.pow(2, (midi - 69 + cents / 100) / 12);
  }

  function formatNote(midi, alias = '', forceMode = null) {
    const mode = forceMode || state.appMode;
    const rounded = Math.round(midi);
    const pc = ((rounded % 12) + 12) % 12;
    const oct = Math.floor(rounded / 12) - 1;

    if (mode === 'basic') {
      const bSys = (state.basicNaming === 'solfege') ? NOTE_SYSTEMS.solfege : NOTE_SYSTEMS.english;
      if (bSys.nat[pc] !== undefined) {
        return { name: bSys.nat[pc], octave: oct, full: `${bSys.nat[pc]}${oct}` };
      }
      const bAcc = bSys[state.basicAccMode] || bSys.auto;
      const bNm = bAcc[pc] || STD_EN_NOTES[pc];
      return { name: bNm, octave: oct, full: `${bNm}${oct}` };
    }
    if (alias && alias.trim()) {
      const m = alias.trim().match(/^(.+?)(\d)$/);
      if (m) return { name: m[1], octave: parseInt(m[2], 10), full: alias.trim() };
      return { name: alias.trim(), octave: oct, full: alias.trim() };
    }
    const sys = NOTE_SYSTEMS[state.naming] || NOTE_SYSTEMS.english;
    if (state.whiteMode === 'flat_cb_fb' && sys.wFlat[pc]) {
      const w = sys.wFlat[pc];
      return { name: w.n, octave: oct + w.s, full: `${w.n}${oct + w.s}` };
    }
    if (state.whiteMode === 'sharp_es_bs' && sys.wSharp[pc]) {
      const w = sys.wSharp[pc];
      return { name: w.n, octave: oct + w.s, full: `${w.n}${oct + w.s}` };
    }
    if (sys.nat[pc] !== undefined) {
      return { name: sys.nat[pc], octave: oct, full: `${sys.nat[pc]}${oct}` };
    }
    const acc = sys[state.accMode] || sys.auto;
    const nm = acc[pc] || STD_EN_NOTES[pc];
    return { name: nm, octave: oct, full: `${nm}${oct}` };
  }

  // ======================================================================
  // 6. High-Output Audio Synthesis Bus (Soft-Clipper + Compressor + Harmonic Boost!)
  // ======================================================================
  let audioCtx = null;
  let masterOutBus = null;
  let droneNodes = null;

  function createSoftClipCurve() {
    const n = 2048;
    const curve = new Float32Array(n);
    const k = 2.4;
    const norm = Math.tanh(k);
    for (let i = 0; i < n; i++) {
      const x = (i * 2) / (n - 1) - 1;
      curve[i] = Math.tanh(k * x) / norm;
    }
    return curve;
  }

  function ensureAudio() {
    if (!audioCtx) {
      const AC = window.AudioContext || window.webkitAudioContext;
      if (AC) {
        audioCtx = new AC();
        // Build loud, zero-clipping studio master bus (Compressor -> Soft Clipper -> Destination)
        const comp = audioCtx.createDynamicsCompressor();
        comp.threshold.value = -14;
        comp.knee.value = 12;
        comp.ratio.value = 4;
        comp.attack.value = 0.003;
        comp.release.value = 0.12;

        const shaper = audioCtx.createWaveShaper();
        shaper.curve = createSoftClipCurve();
        shaper.oversample = '2x';

        comp.connect(shaper).connect(audioCtx.destination);
        masterOutBus = comp;
      }
    }
    if (audioCtx && audioCtx.state === 'suspended') audioCtx.resume().catch(() => {});
    return audioCtx;
  }

  function getEffectiveVolume() {
    return state.muted ? 0 : state.volume;
  }

  function getBoostedGain(baseGain, freq = 440) {
    // Equal-loudness compensation for low notes (< 180Hz), cleanly scaled to 0..100% cap
    const lowComp = freq < 180 ? (1.0 + (180 - Math.max(30, freq)) / 135) : 1.0;
    const volRatio = Math.min(1.0, Math.max(0, getEffectiveVolume() / 100));
    return Math.min(0.95, baseGain * volRatio * lowComp);
  }

  function hasNativeAudioSynthBridge() {
    return Boolean(window.AndroidBridge && typeof window.AndroidBridge.setGuideTone === 'function');
  }

  function syncNativeAudioOutputState() {
    const br = window.AndroidBridge;
    if (!br || typeof br.setOutputVolume !== 'function') return;
    const vol01 = Math.max(0, Math.min(1, getEffectiveVolume() / 100));
    const effMuted = Boolean(state.muted || state.volume <= 0);
    try {
      br.setOutputVolume(vol01, effMuted);
      const guideAudible = Boolean(state.appMode === 'pro' && state.droneOn && !state.tunerMuted && !effMuted);
      const freq = state.guideToneHz || state.targetFreq || getEffectiveA4();
      br.setGuideTone(guideAudible, Number.isFinite(freq) ? freq : 440.0);
    } catch (e) {}
  }

  function playClick(hi = false) {
    if (!state.clickSound || getEffectiveVolume() <= 0) return;
    if (hasNativeAudioSynthBridge()) {
      try {
        syncNativeAudioOutputState();
        window.AndroidBridge.triggerUiSound(hi ? 2 : 1);
      } catch (e) {}
      return;
    }
    try {
      const ctx = ensureAudio();
      if (!ctx || !masterOutBus) return;
      const now = ctx.currentTime;
      const osc = ctx.createOscillator();
      const g = ctx.createGain();
      osc.type = 'triangle';
      osc.frequency.setValueAtTime(hi ? 1480 : 1080, now);
      osc.frequency.exponentialRampToValueAtTime(320, now + 0.016);
      g.gain.setValueAtTime(getBoostedGain(0.08, 1000), now);
      g.gain.exponentialRampToValueAtTime(0.0001, now + 0.019);
      osc.connect(g).connect(masterOutBus);
      osc.start(now);
      osc.stop(now + 0.021);
    } catch (e) {}
  }

  // String-selection preview pluck intentionally removed so tuning / locking strings never emits stray notes.
  function playPluck() {}

  // Native C++17 Oboe Guide Tone (with WebAudio fallback only for non-Android browser preview)
  function toggleDrone(force) {
    const next = typeof force === 'boolean' ? force : !state.droneOn;
    if (!next) {
      if (droneNodes && audioCtx) {
        try {
          const now = audioCtx.currentTime;
          droneNodes.masterGain.gain.setTargetAtTime(0.0001, now, 0.025);
          const old = droneNodes;
          setTimeout(() => {
            try { old.osc1.stop(); old.osc2.stop(); old.osc3.stop(); } catch (e) {}
          }, 90);
        } catch (e) {}
      }
      droneNodes = null;
      state.droneOn = false;
      syncNativeAudioOutputState();
    } else {
      if (state.appMode === 'pro' && getActivePresetInfo().strings.length === 0) {
        state.showChromaticBar = true;
      }
      state.guideToneHz = state.targetFreq || getEffectiveA4();
      state.droneOn = true;
      if (hasNativeAudioSynthBridge()) {
        syncNativeAudioOutputState();
      } else {
        const ctx = ensureAudio();
        if (!ctx || !masterOutBus) {
          syncUI();
          return;
        }
        if (droneNodes) {
          try { droneNodes.osc1.stop(); droneNodes.osc2.stop(); droneNodes.osc3.stop(); } catch (e) {}
          droneNodes = null;
        }
        const now = ctx.currentTime;
        const freq = state.guideToneHz || state.targetFreq || getEffectiveA4();
        const osc1 = ctx.createOscillator();
        const osc2 = ctx.createOscillator();
        const osc3 = ctx.createOscillator();
        const lpf = ctx.createBiquadFilter();
        const g2 = ctx.createGain();
        const g3 = ctx.createGain();
        const masterGain = ctx.createGain();
        osc1.type = 'triangle';
        osc2.type = 'sawtooth';
        osc3.type = 'sine';
        osc1.frequency.setValueAtTime(freq, now);
        osc2.frequency.setValueAtTime(freq, now);
        osc3.frequency.setValueAtTime(freq * 2, now);
        lpf.type = 'lowpass';
        lpf.frequency.setValueAtTime(Math.min(3600, Math.max(480, freq * 5.2)), now);
        lpf.Q.value = 0.9;
        g2.gain.value = freq < 150 ? 0.62 : 0.36;
        g3.gain.value = freq < 150 ? 0.45 : 0.20;
        const targetAmp = (state.tunerMuted || state.muted || state.volume <= 0)
          ? 0.0001
          : getBoostedGain(0.46, freq);
        masterGain.gain.setValueAtTime(0.0001, now);
        masterGain.gain.linearRampToValueAtTime(targetAmp, now + 0.045);
        osc1.connect(masterGain);
        osc2.connect(lpf).connect(g2).connect(masterGain);
        osc3.connect(g3).connect(masterGain);
        masterGain.connect(masterOutBus);
        osc1.start(now);
        osc2.start(now);
        osc3.start(now);
        droneNodes = { osc1, osc2, osc3, lpf, g2, g3, masterGain };
      }
    }
    syncUI();
  }

  function playFootswitchClunk(engaged) {
    if (!state.clickSound || getEffectiveVolume() <= 0) return;
    if (hasNativeAudioSynthBridge()) {
      try {
        syncNativeAudioOutputState();
        window.AndroidBridge.triggerUiSound(engaged ? 3 : 4);
      } catch (e) {}
      return;
    }
    try {
      const ctx = ensureAudio();
      if (!ctx || !masterOutBus) return;
      const now = ctx.currentTime;
      const o1 = ctx.createOscillator();
      const g1 = ctx.createGain();
      o1.type = 'triangle';
      o1.frequency.setValueAtTime(engaged ? 175 : 205, now);
      o1.frequency.exponentialRampToValueAtTime(58, now + 0.032);
      g1.gain.setValueAtTime(getBoostedGain(0.16, 150), now);
      g1.gain.exponentialRampToValueAtTime(0.0001, now + 0.036);
      o1.connect(g1).connect(masterOutBus);
      o1.start(now);
      o1.stop(now + 0.038);
    } catch (e) {}
  }

  function updateDronePitch() {
    if (hasNativeAudioSynthBridge()) {
      syncNativeAudioOutputState();
      return;
    }
    if (!state.droneOn || !droneNodes || !audioCtx) return;
    const now = audioCtx.currentTime;
    const freq = state.guideToneHz || state.targetFreq || getEffectiveA4();
    droneNodes.osc1.frequency.setTargetAtTime(freq, now, 0.02);
    droneNodes.osc2.frequency.setTargetAtTime(freq, now, 0.02);
    droneNodes.osc3.frequency.setTargetAtTime(freq * 2, now, 0.02);
    droneNodes.lpf.frequency.setTargetAtTime(Math.min(3600, Math.max(480, freq * 5.2)), now, 0.03);
    droneNodes.g2.gain.setTargetAtTime(freq < 150 ? 0.62 : 0.36, now, 0.03);
    droneNodes.g3.gain.setTargetAtTime(freq < 150 ? 0.45 : 0.20, now, 0.03);
    const amp = (state.muted || state.volume <= 0 || state.tunerMuted) ? 0.0001 : getBoostedGain(0.46, freq);
    droneNodes.masterGain.gain.setTargetAtTime(amp, now, 0.03);
  }

  // ======================================================================
  // Android Native Bridge (Model 110 C++17 RealtimeTuner + Oboe)
  // ======================================================================
  const nativeBridgeCache = {};

  function hasNativeTunerBridge() {
    return Boolean(window.AndroidBridge && typeof window.AndroidBridge.pollTunerFrame === 'function');
  }

  function callAndroidBridge(method, arg) {
    const br = window.AndroidBridge;
    if (!br || typeof br[method] !== 'function') return undefined;
    const key = String(arg);
    if (nativeBridgeCache[method] === key) return undefined;
    nativeBridgeCache[method] = key;
    try {
      return br[method](arg);
    } catch (e) {
      return undefined;
    }
  }

  function computeAutoSnapRangeCents(targets) {
    if (!Array.isArray(targets) || targets.length === 0) return 0;
    if (targets.length === 1) return 220;
    const sorted = targets.filter(hz => typeof hz === 'number' && hz > 0).slice().sort((a, b) => a - b);
    if (sorted.length < 2) return 220;
    let minGap = Infinity;
    for (let i = 1; i < sorted.length; i++) {
      const gap = 1200 * Math.log2(sorted[i] / sorted[i - 1]);
      if (gap >= 50 && gap < minGap) minGap = gap;
    }
    if (!Number.isFinite(minGap)) return 220;
    return Math.max(120, Math.min(220, Math.round(minGap * 0.45)));
  }

  function buildNativeTunerConfigJson() {
    const info = getActivePresetInfo();
    const a4 = getEffectiveA4();
    const modeStr = (state.tuneMode === 'POLY' && info.polyAllowed) ? 'poly' : 'mono';
    const usingExternal = Boolean(state.externalInputConnected && state.audioInputRoute === 'external');
    const usePickup = (state.appMode === 'basic')
      ? usingExternal
      : (usingExternal || state.inputProfile === 'pickup');
    const profileStr = usePickup ? 'pickup' : 'mic';
    const respStr = 'standard';
    const gateVal = state.appMode === 'pro' ? state.noiseGateDb : -68;

    let targets = [];
    if (info.strings.length > 0) {
      targets = info.strings.map((s, idx) => {
        const sh = getStringSemitoneShift(info.presetKey, idx);
        return Number(midiToFreq(s.midi + sh, a4, s.centsOffset || 0).toFixed(5));
      });
    }

    let lockedHz = 0;
    if (modeStr === 'mono' && !state.autoString) {
      if (info.strings.length > 0) {
        const idx = Math.max(0, Math.min(state.selectedStrIdx, info.strings.length - 1));
        const s = info.strings[idx];
        const sh = getStringSemitoneShift(info.presetKey, idx);
        lockedHz = Number(midiToFreq(s.midi + sh, a4, s.centsOffset || 0).toFixed(5));
      } else {
        const m = Number.isFinite(state.detectedMidi) ? state.detectedMidi : 69;
        lockedHz = Number(midiToFreq(m, a4, 0).toFixed(5));
      }
    }

    const snapRange = (lockedHz > 0) ? 0 : computeAutoSnapRangeCents(targets);
    // Basic mode locks noise suppression to 'strong'; external LINE ('pickup') always bypasses to 'standard'.
    const effNoiseSupp = (profileStr === 'pickup')
      ? 'standard'
      : (state.appMode === 'basic' ? 'strong' : (state.noiseSuppression === 'strong' ? 'strong' : 'standard'));
    return JSON.stringify({
      mode: modeStr,
      inputProfile: profileStr,
      noiseSuppression: effNoiseSupp,
      responseMode: respStr,
      referenceHz: Number(a4.toFixed(4)),
      gateDbfs: gateVal,
      lockedTargetHz: lockedHz,
      monoSnapRangeCents: snapRange,
      targetsHz: targets
    });
  }

  function canInterceptNativeBack() {
    const dlgOpen = Boolean(document.querySelector('dialog[open]'));
    const popEl = document.getElementById('basicPresetPopover');
    const basicPopOpen = Boolean(popEl && !popEl.hidden);
    return dlgOpen || Boolean(state.pitchEditOpen) || Boolean(state.chrOctPopOpen) || basicPopOpen;
  }

  function syncNativeBridgeAll() {
    if (!window.AndroidBridge) return;
    const isLightBar = (state.background === 'light' || state.background === 'mid-light');
    callAndroidBridge('setStageTheme', isLightBar ? 'light' : 'dark');
    callAndroidBridge('setKeepScreenOn', Boolean(state.inputSource === 'mic' || state.droneOn));
    callAndroidBridge('setBackIntercept', Boolean(canInterceptNativeBack()));
    if (hasNativeTunerBridge()) {
      const preferMic = !(state.externalInputConnected && state.audioInputRoute === 'external');
      callAndroidBridge('updateTunerConfig', buildNativeTunerConfigJson());
      callAndroidBridge('setPreferBuiltInMic', Boolean(preferMic));
      callAndroidBridge('setTunerMuted', Boolean(state.appMode === 'pro' && state.tunerMuted));
    }
    syncNativeAudioOutputState();
  }

  window.__tuner110OnAppPaused = function () {
    if (state.droneOn) {
      state.droneOn = false;
      syncUI();
    }
    flushSaveState();
  };

  function resetNativeNoteConfirmDebounce() {
    state.nativeHasConfirmedNote = false;
    state.nativePendingHits = 0;
    state.nativePendingTargetHz = 0;
    state.nativePendingSeq = -1;
  }

  // Only a debug JNI poll during a local capture carries a traceSession.
  let pendingTrace = null;
  // Only sampled for the first draw after an opt-in Debug poll.
  let traceBandSource = 0, traceBandSpeed = 0;
  function observeTrace(f, stage) {
    try {
      const active = state.nativeSignalActive && !f.muted;
      window.Model110Trace.observe(f.traceSession, f.sequence, stage, performance.now(), active,
        active ? state.detectedFreq : 0, state.targetFreq, state.centDiff,
        state.displayCent, state.proReadoutCent, active ? (state.lastTrackedNativeSeq || 0) : 0,
        stage === 4 ? traceBandSource : 0, stage === 4 ? traceBandSpeed : 0);
    } catch (e) {} // A diagnostic failure must not interrupt tuning.
  }

  function applyNativeFrame(f) {
    if (!f || typeof f !== 'object') return;
    canvasDirty = true;
    if (typeof f.peakDbfs === 'number') state.nativePeakDbfs = f.peakDbfs;
    state.nativeClipped = Boolean(f.clipped);
    if (f.traceSession) {
      pendingTrace = f;
      traceBandSource = 0;
      traceBandSpeed = 0;
    }
    if (f.muted) {
      if (f.traceSession) observeTrace(f, 3);
      return;
    }

    const info = getActivePresetInfo();
    const a4 = getEffectiveA4();

    if (f.activeMode === 'POLY' && Array.isArray(f.strings)) {
      const polyInterpA = 0.78;
      state.nativePolyStatus = f.strings.map((st, idx) => {
        if (st && st.status === 'tracked' && typeof st.cents === 'number') {
          const prev = (state.nativePolyStatus[idx] === 'tracked' && typeof state.polyCents[idx] === 'number')
            ? state.polyCents[idx]
            : st.cents;
          const clamped = Math.max(-50, Math.min(50, st.cents));
          state.polyCents[idx] = prev + (clamped - prev) * polyInterpA;
          return 'tracked';
        }
        if (st && st.status === 'ambiguous') {
          state.polyCents[idx] = 0;
          return 'ambiguous';
        }
        return 'missing';
      });
      return;
    }

    if (f.mono && f.mono.status === 'tracked' && typeof f.mono.hz === 'number') {
      const nowTs = performance.now();
      const candTarget = (typeof f.mono.targetHz === 'number' && f.mono.targetHz > 0) ? f.mono.targetHz : f.mono.hz;
      const seqNum = (typeof f.sequence === 'number') ? f.sequence : -1;
      const sameDisplayedNote = (state.targetFreq > 0 && Math.abs(1200 * Math.log2(candTarget / state.targetFreq)) <= 55);
      const adjacentGlide = (state.detectedFreq > 0 && Math.abs(1200 * Math.log2(f.mono.hz / state.detectedFreq)) <= 85);
      if (state.nativeHasConfirmedNote && state.autoString && !sameDisplayedNote && !adjacentGlide) {
        if (seqNum < 0 || seqNum !== state.nativePendingSeq) {
          state.nativePendingSeq = seqNum;
          if (state.nativePendingTargetHz > 0 && Math.abs(1200 * Math.log2(candTarget / state.nativePendingTargetHz)) <= 55) {
            state.nativePendingHits += 1;
          } else {
            state.nativePendingTargetHz = candTarget;
            state.nativePendingHits = 1;
          }
        }
        const reqHits = (candTarget > 1150 && typeof f.clarity === 'number' && f.clarity >= 0.70) ? 1 : 3;
        if (state.nativePendingHits < reqHits) {
          if (f.traceSession) observeTrace(f, 2);
          return;
        }
      }
      state.nativeHasConfirmedNote = true;
      state.nativePendingHits = 0;
      state.nativePendingTargetHz = 0;

      const wasActive = state.nativeSignalActive;
      const prevTarget = state.targetFreq;
      const prevTrackTs = state.nativeLastTrackTs || 0;
      state.nativeSignalActive = true;
      state.nativeLastTrackTs = nowTs;
      state.nativeClarity = (typeof f.clarity === 'number' && Number.isFinite(f.clarity))
        ? Math.max(0, Math.min(1, f.clarity))
        : 0.85;

      if (Array.isArray(f.harmonics)) {
        for (let k = 0; k < 4; k++) {
          const h = f.harmonics[k];
          state.nativeHarmonics[k] = h ? {
            status: h.status,
            cents: h.cents || 0,
            amplitude: h.amplitude || 0,
            confidence: (typeof h.confidence === 'number' && Number.isFinite(h.confidence))
              ? Math.max(0, Math.min(1, h.confidence))
              : (h.status === 'tracked' ? 0.78 : 0),
            phaseRad: (typeof h.phaseRad === 'number' && Number.isFinite(h.phaseRad)) ? h.phaseRad : 0
          } : null;
        }
      }

      if (typeof f.mono.targetHz === 'number' && f.mono.targetHz > 0) {
        state.targetFreq = f.mono.targetHz;
      }
      const highRestrike = (state.targetFreq > 1150 && (nowTs - prevTrackTs > 110));
      const switchedTarget = !wasActive || Math.abs(state.targetFreq - prevTarget) > 0.05 || highRestrike;
      if (switchedTarget) {
        state.nativeNoteStreak = 1;
        state.lastTrackedNativeSeq = f.sequence;
      } else if (f.sequence !== state.lastTrackedNativeSeq) {
        state.lastTrackedNativeSeq = f.sequence;
        state.nativeNoteStreak = (state.nativeNoteStreak || 1) + 1;
      }
      if (typeof f.mono.cents === 'number') {
        let maxDispC = 56;
        if (!state.autoString) {
          maxDispC = 240;
        } else if (info.strings.length > 0) {
          const curTargets = info.strings.map((s, idx) => {
            const sh = getStringSemitoneShift(info.presetKey, idx);
            return midiToFreq(s.midi + sh, a4, s.centsOffset || 0);
          });
          maxDispC = computeAutoSnapRangeCents(curTargets);
        }
        const rawC = Math.max(-maxDispC, Math.min(maxDispC, f.mono.cents));
        if (switchedTarget) {
          state.centDiff = rawC;
          state.displayCent = rawC;
          state.proCentSmoothed = rawC;
          state.proReadoutCent = rawC;
          state.lastProReadoutTs = nowTs;
          for (let k = 0; k < 4; k++) {
            const nh = state.nativeHarmonics[k];
            state.nativeDisplayHarmCents[k] = (nh && nh.status === 'tracked') ? nh.cents : rawC;
          }
        } else {
          // Pass C++ CRLB + Kalman-1Euro state estimate directly without redundant JS EMA lag
          state.centDiff = rawC;
        }
      }
      if (state.targetFreq > 0) {
        state.detectedFreq = state.targetFreq * Math.pow(2, state.proReadoutCent / 1200);
      } else {
        state.detectedFreq = f.mono.hz;
      }

      if (info.strings.length > 0) {
        if (state.autoString && !state.pitchEditOpen &&
            typeof f.matchedString === 'number' &&
            f.matchedString >= 0 && f.matchedString < info.strings.length) {
          if (state.selectedStrIdx !== f.matchedString) {
            state.selectedStrIdx = f.matchedString;
            renderHeadstockOrProStrings();
          }
        }
        const curS = info.strings[state.selectedStrIdx] || info.strings[0];
        if (curS) {
          const sh = getStringSemitoneShift(info.presetKey, state.selectedStrIdx);
          state.detectedMidi = curS.midi + sh;
        }
      } else if (state.autoString) {
        const refHz = (typeof f.mono.targetHz === 'number' && f.mono.targetHz > 0) ? f.mono.targetHz : f.mono.hz;
        const near = Math.max(12, Math.min(108, Math.round(69 + 12 * Math.log2(refHz / a4))));
        const prevMidi = state.detectedMidi;
        state.detectedMidi = near;
        state.chromaticOctave = getWrittenOctave(near, getActiveTranspositionSemi(info));
        if (state.appMode === 'pro' && prevMidi !== near) renderHeadstockOrProStrings();
      }
      if (f.traceSession) observeTrace(f, 0);
    } else {
      state.nativePendingHits = 0;
      state.nativePendingTargetHz = 0;
      const nativeHoldMs = (state.targetFreq > 1150) ? ((state.nativeNoteStreak >= 2) ? 950 : 280) : 360;
      if (performance.now() - state.nativeLastTrackTs > nativeHoldMs) {
        state.nativeSignalActive = false;
        state.nativeClarity = 0;
        state.nativeHarmonics = [null, null, null, null];
      }
      if (f.traceSession) observeTrace(f, 1);
    }
  }
  window.__tuner110ApplyNativeFrame = applyNativeFrame;

  function pollNativeBridgeFrame() {
    if (!hasNativeTunerBridge() || !state.nativeEngineRunning) return;
    try {
      const raw = window.AndroidBridge.pollTunerFrame();
      if (raw && raw.length > 2) {
        applyNativeFrame(JSON.parse(raw));
      }
    } catch (e) {}
  }

  function toggleLiveMic(enable, silentBoot = false) {
    if (!enable) {
      if (hasNativeTunerBridge() && typeof window.AndroidBridge.stopTuner === 'function') {
        try { window.AndroidBridge.stopTuner(); } catch (e) {}
      }
      state.nativeEngineRunning = false;
      state.nativeSignalActive = false;
      state.nativeHarmonics = [null, null, null, null];
      state.nativePolyStatus = [];
      state.inputSource = 'sim';
      recalcPitch();
      syncUI();
      return;
    }

    if (hasNativeTunerBridge() && typeof window.AndroidBridge.startTuner === 'function') {
      try {
        delete nativeBridgeCache.updateTunerConfig;
        delete nativeBridgeCache.setTunerMuted;
        syncNativeBridgeAll();
        const started = window.AndroidBridge.startTuner();
        if (started) {
          state.nativeEngineRunning = true;
          state.nativeSignalActive = false;
          state.centDiff = 0;
          state.displayCent = 0;
          state.inputSource = 'mic';
          syncUI();
          if (!silentBoot) {
            showToast(t('toastLiveMicOn'));
          }
        } else {
          // Permission dialog is pending; __tuner110OnAudioPermission will resume once granted.
          state.nativeEngineRunning = false;
          state.nativeSignalActive = false;
          state.inputSource = 'sim';
          syncUI();
        }
      } catch (e) {}
      return;
    }

    if (!silentBoot) {
      showToast(t('toastLiveMicNativeOnly'));
    }
  }

  const extAudioDlg = document.getElementById('externalAudioDialog');
  const confirmActionDlg = document.getElementById('confirmActionDialog');
  let pendingConfirmCallback = null;

  function openConfirmActionDialog({ title, message, confirmLabel, onConfirm }) {
    if (!confirmActionDlg) {
      if (typeof onConfirm === 'function') onConfirm();
      return;
    }
    pendingConfirmCallback = (typeof onConfirm === 'function') ? onConfirm : null;
    document.getElementById('confirmActionTitle').textContent = title || '';
    document.getElementById('confirmActionBody').textContent = message || '';
    document.getElementById('btnConfirmActionCancel').textContent = t('btnCancel');
    document.getElementById('btnConfirmActionExec').textContent = confirmLabel || t('btnConfirmResetAction');
    document.getElementById('btnCloseConfirmActionDlg').setAttribute('aria-label', t('ariaClose'));
    if (!confirmActionDlg.open) {
      try { confirmActionDlg.showModal(); } catch (e) {}
    }
    syncNativeBridgeAll();
  }

  function closeConfirmActionDialog() {
    pendingConfirmCallback = null;
    if (confirmActionDlg && confirmActionDlg.open) {
      confirmActionDlg.close();
    }
    syncNativeBridgeAll();
  }

  function renderExternalAudioPrompt() {
    const devLabel = state.externalInputName || t('lblUsbAudioDevice');
    document.getElementById('btnCloseExtAudioDlg').setAttribute('aria-label', t('ariaClose'));
    document.getElementById('extAudioDialogTitle').textContent = t('extDlgTitleUnified');
    document.getElementById('extAudioDeviceBadge').textContent = devLabel;
    document.getElementById('extAudioLead').textContent = t('extDlgLeadUnified');
    document.getElementById('lblExtCardExternalTitle').textContent = t('extCardExternalTitle');
    document.getElementById('lblExtCardExternalSub').textContent = t('extCardExternalSub');
    document.getElementById('lblExtCardBuiltinTitle').textContent = t('extCardBuiltinTitle');
    document.getElementById('lblExtCardBuiltinSub').textContent = t('extCardBuiltinSub');
    document.getElementById('lblRememberExtDevice').textContent = state.externalInputName
      ? t('extRememberDevice', { device: devLabel })
      : t('extRememberStatic');
    document.getElementById('lblExtAudioFootNote').textContent = t('extFootNote');
  }

  function applyAudioInputRouteChoice(route, saveRememberIfChecked = false, showFeedback = true) {
    const nextRoute = (route === 'external' && state.externalInputConnected) ? 'external' : 'builtin';
    state.audioInputRoute = nextRoute;
    state.inputProfile = (nextRoute === 'external') ? 'pickup' : 'mic';

    if (state.externalInputKey) {
      if (saveRememberIfChecked) {
        const chk = document.getElementById('chkRememberExtDevice');
        if (chk && chk.checked) {
          state.rememberedExtDevices[state.externalInputKey] = nextRoute;
        }
      } else if (state.rememberedExtDevices[state.externalInputKey]) {
        // Manual change in Settings updates any saved preference for this device so user is never stuck!
        state.rememberedExtDevices[state.externalInputKey] = nextRoute;
      }
    }

    if (extAudioDlg && extAudioDlg.open) {
      extAudioDlg.close();
    }
    syncUI();
    if (showFeedback) {
      showToast(nextRoute === 'external' ? t('toastSwitchedExternal') : t('toastUsingBuiltin'));
    }
  }

  window.__tuner110OnExternalAudioInput = function (connected, devName, devKey) {
    const wasUsingExternal = (state.externalInputConnected && state.audioInputRoute === 'external');
    state.externalInputConnected = Boolean(connected);
    state.externalInputName = (devName || '').trim();
    state.externalInputKey = (devKey || devName || (connected ? 'usb_default' : '')).trim();

    if (!connected) {
      state.audioInputRoute = 'builtin';
      state.inputProfile = 'mic';
      if (extAudioDlg && extAudioDlg.open) extAudioDlg.close();
      syncUI();
      if (wasUsingExternal) {
        showToast(t('toastExtDisconnected'));
      }
      return;
    }

    // Default safely to built-in mic while checking saved preference or asking the user
    const savedChoice = state.externalInputKey ? state.rememberedExtDevices[state.externalInputKey] : null;
    if (savedChoice === 'external' || savedChoice === 'builtin') {
      state.audioInputRoute = savedChoice;
      state.inputProfile = (savedChoice === 'external') ? 'pickup' : 'mic';
      syncUI();
      if (savedChoice === 'external') {
        showToast(t('toastExtRemembered', { device: state.externalInputName || 'USB' }));
      }
      return;
    }

    state.audioInputRoute = 'builtin';
    state.inputProfile = 'mic';
    syncUI();

    const chk = document.getElementById('chkRememberExtDevice');
    if (chk) chk.checked = false;
    renderExternalAudioPrompt();
    if (extAudioDlg && !extAudioDlg.open) {
      try { extAudioDlg.showModal(); } catch (e) {}
    }
  };

  window.__tuner110OnAudioPermission = function (granted) {
    if (granted) {
      toggleLiveMic(true, true);
    } else {
      state.nativeEngineRunning = false;
      state.nativeSignalActive = false;
      state.inputSource = 'sim';
      syncUI();
      showToast(t('toastMicPermReq'));
    }
  };

  // ======================================================================
  // 7. Pitch Calculation & Mode Resolution
  // ======================================================================
  function resolveMode() {
    const info = getActivePresetInfo();
    if (!info.polyAllowed || state.tuneMode !== 'POLY') {
      state.tuneMode = 'MONO';
      state.resolvedMode = 'MONO';
    } else {
      state.resolvedMode = 'POLY';
      if (info.strings.length > 0) state.autoString = true;
    }
  }

  function getActiveTranspositionSemi(info) {
    if (state.appMode === 'pro' && info && info.strings.length === 0) {
      return TRANSPOSE_SEMI[state.proTranspose] || 0;
    }
    return 0;
  }

  function getWrittenOctave(midi, transSemi) {
    return Math.max(0, Math.min(8, Math.floor((midi - transSemi) / 12) - 1));
  }

  function getConcertMidiInOctave(octave, midi, transSemi) {
    const pc = (((midi - transSemi) % 12) + 12) % 12;
    return (octave + 1) * 12 + pc + transSemi;
  }

  function recalcPitch() {
    const a4 = getEffectiveA4();
    const info = getActivePresetInfo();
    if (info.strings.length > 0) {
      state.selectedStrIdx = Math.max(0, Math.min(state.selectedStrIdx, info.strings.length - 1));
      const s = info.strings[state.selectedStrIdx];
      const shift = getStringSemitoneShift(info.presetKey, state.selectedStrIdx);
      const effMidi = s.midi + shift;
      state.detectedMidi = effMidi;
      state.targetFreq = midiToFreq(effMidi, a4, s.centsOffset || 0);
    } else {
      const baseMidi = Number.isFinite(state.detectedMidi) ? state.detectedMidi : 69;
      state.detectedMidi = Math.max(12, Math.min(108, baseMidi));
      state.targetFreq = midiToFreq(state.detectedMidi, a4, 0);
      if (state.appMode === 'pro') {
        state.chromaticOctave = getWrittenOctave(state.detectedMidi, getActiveTranspositionSemi(info));
      }
    }
    if (state.inputSource === 'sim') {
      state.centDiff = state.simCent;
      state.detectedFreq = state.targetFreq * Math.pow(2, state.centDiff / 1200);
    } else if (!state.nativeSignalActive) {
      state.centDiff = 0;
      state.detectedFreq = 0;
    }
    state.guideToneHz = state.targetFreq || getEffectiveA4();
    resetNativeNoteConfirmDebounce();
    canvasDirty = true;
    updateDronePitch();
  }



  // ======================================================================
  // 8. Headstocks, Octave Subscripts & Method 1 Pitch Edit Dock
  // ======================================================================
  function isStringMarkedTuned(presetKey, strIndex) {
    const map = state.tunedStringsByPreset[presetKey];
    return Boolean(map && map[strIndex]);
  }

  function clearTunedStringsForPreset(presetKey) {
    if (presetKey && state.tunedStringsByPreset[presetKey]) {
      delete state.tunedStringsByPreset[presetKey];
    }
    lastTunedDomSig = '';
  }

  let lastTunedDomSig = '';
  function syncTunedStringGreenDOM(info, activeInTuneIdx, isCurrentlyInTune) {
    if (!info) return;
    const isBasic = (state.appMode === 'basic');
    const greenEnabled = isBasic ? Boolean(state.basicGreenString) : Boolean(state.proGreenString);
    const pMap = (greenEnabled && info.presetKey && state.tunedStringsByPreset[info.presetKey]) || {};
    const polyMode = (state.resolvedMode === 'POLY' && info.polyAllowed && info.strings.length > 0);
    let maskBits = 0;
    let polyBits = 0;
    for (let i = 0; i < info.strings.length && i < 30; i++) {
      if (pMap[i]) maskBits |= (1 << i);
      if (polyMode && state.polyLockLatched[i]) polyBits |= (1 << i);
    }
    const liveIdx = (greenEnabled && !polyMode && isCurrentlyInTune) ? activeInTuneIdx : -1;
    const chrGreen = (greenEnabled && !isBasic && info.strings.length === 0 && isCurrentlyInTune);
    const sig = `${state.appMode}:${info.presetKey}:${greenEnabled ? 1 : 0}:${liveIdx}:${maskBits}:${polyBits}:${chrGreen ? state.detectedMidi : -1}`;
    if (sig === lastTunedDomSig) return;
    lastTunedDomSig = sig;

    if (isBasic) {
      const host = document.getElementById('headstockContainer');
      if (!host) return;
      host.querySelectorAll('.str-box[data-pick-str]').forEach(btn => {
        const idx = parseInt(btn.dataset.pickStr, 10);
        const liveGreen = greenEnabled && (polyMode ? Boolean(state.polyLockLatched[idx]) : (idx === liveIdx));
        const doneGreen = greenEnabled && !liveGreen && Boolean(pMap[idx]);
        btn.classList.toggle('is-in-tune-green', liveGreen);
        btn.classList.toggle('is-tuned-done', doneGreen);
      });
    } else {
      const proRow = document.getElementById('proStringsRow');
      if (!proRow) return;
      if (info.strings.length === 0) {
        proRow.querySelectorAll('.pro-str-box').forEach(btn => {
          const hit = chrGreen && (btn.classList.contains('is-selected') || btn.classList.contains('is-chr-live'));
          btn.classList.toggle('is-in-tune-green', hit);
        });
        return;
      }
      proRow.querySelectorAll('.pro-str-box[data-pick-str]').forEach(btn => {
        const idx = parseInt(btn.dataset.pickStr, 10);
        const liveGreen = greenEnabled && (polyMode ? Boolean(state.polyLockLatched[idx]) : (idx === liveIdx));
        const doneGreen = greenEnabled && !liveGreen && Boolean(pMap[idx]);
        btn.classList.toggle('is-in-tune-green', liveGreen);
        btn.classList.toggle('is-tuned-done', doneGreen);
        const col = btn.closest('.pro-str-col');
        if (col) col.classList.toggle('is-tuned-col', liveGreen || doneGreen);
      });
    }
  }

  function buildBasicStrPillHTML(info, strIndex, side, topPct, extraCls = '') {
    const s = info.strings[strIndex];
    const shift = getStringSemitoneShift(info.presetKey, strIndex);
    const fp = formatNote(s.midi + shift);
    const heatVars = getSemitoneHeatmapVars(shift);
    const isSel = (strIndex === state.selectedStrIdx && !state.autoString && state.resolvedMode !== 'POLY');
    const doneCls = (state.basicGreenString && isStringMarkedTuned(info.presetKey, strIndex)) ? 'is-tuned-done' : '';
    const labelHtml = state.basicShowOctave
      ? `${fp.name}<sub>${fp.octave}</sub>`
      : fp.name;
    const sideCls = side === 'right' ? 'is-right' : 'is-left';

    return `
      <button type="button" class="str-box ${sideCls} ${extraCls} ${isSel ? 'is-selected' : ''} ${doneCls}" data-pick-str="${strIndex}" style="top:${topPct.toFixed(3)}%;${heatVars}">
        ${labelHtml}
      </button>
    `;
  }

  function buildHeadstockSVG(type, highlightIdx = -1) {
    const hlColor = state.pitchEditOpen ? '#fbbf24' : '#38bdf8';
    const hexPts = (cx, cy, r) => {
      const pts = [];
      for (let k = 0; k < 6; k++) {
        const a = (30 + 60 * k) * Math.PI / 180;
        pts.push(`${(cx + r * Math.cos(a)).toFixed(1)},${(cy + r * Math.sin(a)).toFixed(1)}`);
      }
      return pts.join(' ');
    };
    const strPoly = (pts, w, col, ink, idx) => {
      const p = pts.map(([x, y]) => `${x},${y}`).join(' ');
      const isHl = (idx === highlightIdx);
      const glow = isHl ? `<polyline points="${p}" fill="none" stroke="${hlColor}" stroke-width="${(w + 4.2).toFixed(1)}" stroke-linecap="round" stroke-linejoin="round" opacity="0.55"/>` : '';
      const core = isHl ? hlColor : col;
      return `${glow}<polyline points="${p}" fill="none" stroke="${ink}" stroke-width="${(w + 1.5).toFixed(1)}" stroke-linecap="round" stroke-linejoin="round"/><polyline points="${p}" fill="none" stroke="${core}" stroke-width="${w}" stroke-linecap="round" stroke-linejoin="round"/>`;
    };

    if (type === 'gtr_3x3') {
      const ink = '#1a0c06';
      const kidneyPeg = (yc, bx0, sx1, isRight, strIdx) => {
        const bw = 29.2, bh = 45.2, bx1 = bx0 + bw, yt = yc - bh / 2, yb = yc + bh / 2;
        const kFull = `M ${(bx1 - 7.2).toFixed(1)} ${(yt + 1.0).toFixed(1)} C ${(bx1 - 1.2).toFixed(1)} ${(yt + 1.8).toFixed(1)}, ${bx1.toFixed(1)} ${(yt + 6.5).toFixed(1)}, ${bx1.toFixed(1)} ${(yt + 13.0).toFixed(1)} L ${bx1.toFixed(1)} ${(yb - 13.0).toFixed(1)} C ${bx1.toFixed(1)} ${(yb - 6.5).toFixed(1)}, ${(bx1 - 1.2).toFixed(1)} ${(yb - 1.8).toFixed(1)}, ${(bx1 - 7.2).toFixed(1)} ${(yb - 1.0).toFixed(1)} C ${(bx0 + 9.0).toFixed(1)} ${(yb + 1.4).toFixed(1)}, ${bx0.toFixed(1)} ${(yc + 13.2).toFixed(1)}, ${bx0.toFixed(1)} ${yc.toFixed(1)} C ${bx0.toFixed(1)} ${(yc - 13.2).toFixed(1)}, ${(bx0 + 9.0).toFixed(1)} ${(yt - 1.4).toFixed(1)}, ${(bx1 - 7.2).toFixed(1)} ${(yt + 1.0).toFixed(1)} Z`;
        const kLow = `M ${bx0.toFixed(1)} ${(yc + 0.5).toFixed(1)} L ${bx1.toFixed(1)} ${(yc + 0.5).toFixed(1)} L ${bx1.toFixed(1)} ${(yb - 13.0).toFixed(1)} C ${bx1.toFixed(1)} ${(yb - 6.5).toFixed(1)}, ${(bx1 - 1.2).toFixed(1)} ${(yb - 1.8).toFixed(1)}, ${(bx1 - 7.2).toFixed(1)} ${(yb - 1.0).toFixed(1)} C ${(bx0 + 9.0).toFixed(1)} ${(yb + 1.4).toFixed(1)}, ${bx0.toFixed(1)} ${(yc + 13.2).toFixed(1)}, ${bx0.toFixed(1)} ${(yc + 0.5).toFixed(1)} Z`;
        const cx = bx1 - 0.4, sw = sx1 - cx + 7.5;
        const isHl = (strIdx === highlightIdx);
        const rimStroke = isHl ? hlColor : ink;
        const tf = isRight ? ' transform="translate(240,0) scale(-1,1)"' : '';
        return `<g data-pick-str="${strIdx}"${tf}>
          <rect x="${(cx + 4.2).toFixed(1)}" y="${(yc - 5.2).toFixed(1)}" width="${sw.toFixed(1)}" height="10.4" fill="#9ea6aa" stroke="${ink}" stroke-width="2.1"/>
          <rect x="${(cx + 4.2).toFixed(1)}" y="${(yc - 4.2).toFixed(1)}" width="${(sw - 1).toFixed(1)}" height="4.2" fill="#cfd5d8"/>
          <rect x="${cx.toFixed(1)}" y="${(yc - 7.5).toFixed(1)}" width="5" height="15" rx="1.6" fill="#c4cbce" stroke="${ink}" stroke-width="2.1"/>
          <path d="${kFull}" fill="#cbd0d3"/>
          <path d="${kLow}" fill="#9ea6aa"/>
          <path d="M ${(bx0 + 4.5).toFixed(1)} ${(yt + 7.5).toFixed(1)} C ${(bx0 + 10).toFixed(1)} ${(yt + 2.2).toFixed(1)}, ${(bx1 - 9).toFixed(1)} ${(yt + 2.8).toFixed(1)}, ${(bx1 - 3.5).toFixed(1)} ${(yt + 6.5).toFixed(1)}" fill="none" stroke="#eef1f2" stroke-width="2.2" stroke-linecap="round"/>
          <path d="${kFull}" fill="none" stroke="${rimStroke}" stroke-width="${isHl ? '3.0' : '2.4'}" stroke-linejoin="round"/>
        </g>`;
      };
      // Approved Variant D: Stepped Raised Center Plateau (Crest Plateau + Beveled Hex-Shield Truss Rod Cover)
      const outerHead = 'M 39.4 30.5 C 45.2 72, 51 132, 50.8 175 C 50.6 208, 47.6 235, 45.8 251.5 C 45.2 257, 46.8 261, 51.2 264.5 C 64.5 275, 72.2 296, 73.8 324.2 L 166.2 324.2 C 167.8 296, 175.5 275, 188.8 264.5 C 193.2 261, 194.8 257, 194.2 251.5 C 192.4 235, 189.4 208, 189.2 175 C 189 132, 194.8 72, 200.6 30.5 C 201.2 26, 199.5 23.5, 194.8 23.2 C 182 22.5, 175.5 19.5, 169.5 13.8 C 165.8 10.3, 161.5 9.4, 154.5 9.4 L 85.5 9.4 C 78.5 9.4, 74.2 10.3, 70.5 13.8 C 64.5 19.5, 58 22.5, 45.2 23.2 C 40.5 23.5, 38.8 26, 39.4 30.5 Z';
      const innerHead = 'M 44.1 31.5 C 49.8 72.5, 55.3 132, 55.1 175 C 54.9 207.5, 52 234.5, 50.3 250.8 C 49.9 255, 51.1 258, 54.6 260.8 C 68.2 271.8, 76.2 294, 78 324.2 L 162 324.2 C 163.8 294, 171.8 271.8, 185.4 260.8 C 188.9 258, 190.1 255, 189.7 250.8 C 188 234.5, 185.1 207.5, 184.9 175 C 184.7 132, 190.2 72.5, 195.9 31.5 C 196.2 28.5, 195 27.2, 192 27 C 179.8 26.2, 173.2 23, 167 17.2 C 163.8 14.4, 160.2 13.8, 154 13.8 L 86 13.8 C 79.8 13.8, 76.2 14.4, 73 17.2 C 66.8 23, 60.2 26.2, 48 27 C 45 27.2, 43.8 28.5, 44.1 31.5 Z';
      const posts = [
        [77.2, 229.2, '#cc8b55'], [77.6, 156.8, '#cc8b55'], [75.8, 83.8, '#cc8b55'],
        [164.2, 83.8, '#c5cbce'], [162.4, 156.8, '#c5cbce'], [162.8, 229.2, '#d2d7da']
      ];
      const nutXs = [81.9, 97.2, 112.4, 127.6, 142.8, 158.1];
      const botXs = [80.4, 96.2, 112.1, 127.9, 143.8, 159.6];
      const widths = [2.1, 1.9, 1.6, 1.5, 1.3, 1.1];

      return `
        <svg class="headstock-svg" viewBox="0 4 240 444" aria-hidden="true">
          ${kidneyPeg(79.8, 6.2, 46.0, false, 2)}
          ${kidneyPeg(79.8, 6.2, 46.0, true, 3)}
          ${kidneyPeg(151.9, 9.6, 51.0, false, 1)}
          ${kidneyPeg(151.9, 9.6, 51.0, true, 4)}
          ${kidneyPeg(224.0, 9.6, 49.0, false, 0)}
          ${kidneyPeg(224.0, 9.6, 49.0, true, 5)}
          <polygon points="73.8,333.5 166.2,333.5 168.4,448 71.6,448" fill="#4c352d"/>
          <polygon points="73.8,333.5 81.2,333.5 79.2,448 71.6,448" fill="#3d2923"/>
          <polygon points="158.8,333.5 166.2,333.5 168.4,448 160.8,448" fill="#3d2923"/>
          <line x1="73.8" y1="333.5" x2="71.6" y2="448" stroke="${ink}" stroke-width="2.6"/>
          <line x1="166.2" y1="333.5" x2="168.4" y2="448" stroke="${ink}" stroke-width="2.6"/>
          <rect x="73.1" y="369.5" width="93.8" height="4.2" fill="#b8bec1" stroke="${ink}" stroke-width="1.8"/>
          <line x1="74.2" y1="370.8" x2="165.8" y2="370.8" stroke="#eef1f2" stroke-width="1.1"/>
          <rect x="72.2" y="415.5" width="95.6" height="4.2" fill="#b8bec1" stroke="${ink}" stroke-width="1.8"/>
          <line x1="73.4" y1="416.8" x2="166.6" y2="416.8" stroke="#eef1f2" stroke-width="1.1"/>
          <circle cx="120" cy="436.5" r="4.8" fill="#e2dac9" opacity="0.82"/>
          <path d="${outerHead}" fill="#f6e7c2" stroke="${ink}" stroke-width="2.6" stroke-linejoin="round"/>
          <path d="${innerHead}" fill="#954520" stroke="${ink}" stroke-width="1.7" stroke-linejoin="round"/>
          <path d="M 49 29.5 C 61 28.8, 67.5 25.5, 74 19.5 C 77 17, 80.5 16.5, 86.5 16.5 L 153.5 16.5 C 159.5 16.5, 163 17, 166 19.5 C 172.5 25.5, 179 28.8, 191 29.5" fill="none" stroke="#783516" stroke-width="2" stroke-linecap="round"/>
          <path d="M 120 236 L 135.5 254 L 139.2 324 L 100.8 324 L 104.5 254 Z" fill="#f6e7c2" stroke="${ink}" stroke-width="1.8" stroke-linejoin="round"/>
          <path d="M 120 240.2 L 132.4 255.5 L 135.8 324 L 104.2 324 L 107.6 255.5 Z" fill="#954520" stroke="${ink}" stroke-width="1.4" stroke-linejoin="round"/>
          ${[[120, 247.5], [108.8, 316.8], [131.2, 316.8]].map(([sx, sy]) => `<circle cx="${sx}" cy="${sy}" r="3" fill="#c8ced1" stroke="${ink}" stroke-width="1.3"/><line x1="${sx - 1.4}" y1="${sy}" x2="${sx + 1.4}" y2="${sy}" stroke="${ink}" stroke-width="1"/><line x1="${sx}" y1="${sy - 1.4}" x2="${sx}" y2="${sy + 1.4}" stroke="${ink}" stroke-width="1"/>`).join('')}
          <rect x="73.8" y="323.8" width="92.4" height="10.4" fill="#f7ebd0" stroke="${ink}" stroke-width="2.2" stroke-linejoin="round"/>
          <line x1="75.5" y1="331.5" x2="164.5" y2="331.5" stroke="#dfd0ae" stroke-width="2"/>
          ${posts.map(([cx, cy, wc], idx) => {
            const isHl = (idx === highlightIdx);
            return `<g data-pick-str="${idx}">
              <circle cx="${cx}" cy="${cy}" r="14.5" fill="#bcc3c6" stroke="${isHl ? hlColor : ink}" stroke-width="${isHl ? '2.6' : '2.0'}"/>
              <path d="M ${cx - 12.2} ${cy - 6} A 13.8 13.8 0 0 1 ${cx + 12.2} ${cy - 6}" fill="none" stroke="#e4e8ea" stroke-width="1.8" stroke-linecap="round"/>
              <polygon points="${hexPts(cx, cy, 11.4)}" fill="#cfd5d8" stroke="${ink}" stroke-width="1.6" stroke-linejoin="round"/>
              <circle cx="${cx}" cy="${cy}" r="7.5" fill="${ink}"/>
              <circle cx="${cx}" cy="${cy}" r="6.5" fill="none" stroke="${wc}" stroke-width="1.9"/>
              <circle cx="${cx}" cy="${cy}" r="5.3" fill="${isHl ? hlColor : '#d4d9dc'}" stroke="${ink}" stroke-width="1.5"/>
            </g>`;
          }).join('')}
          ${posts.map(([cx, cy, wc], i) => {
            const tx = i < 3 ? (cx + 6.5).toFixed(1) : (cx - 6.5).toFixed(1);
            return strPoly([[tx, (cy + 0.5).toFixed(1)], [nutXs[i], 323.8], [nutXs[i], 334.2], [botXs[i], 448]], widths[i], wc, ink, i);
          }).join('')}
        </svg>
      `;
    }

    if (type === 'gtr_6l') {
      const ink = '#381b0a';
      const octPts = '-13.2,-9.8 -7.2,-17.4 7.2,-17.4 13.2,-9.8 13.2,9.8 7.2,17.4 -7.2,17.4 -13.2,9.8';
      const octBot = '-13.2,2.2 13.2,2.2 13.2,9.8 7.2,17.4 -7.2,17.4 -13.2,9.8';
      const headPath = 'M 131.5 23.5 C 136.5 12.5, 146.5 8.8, 160 8.8 L 209.5 8.8 C 223.5 8.8, 232.5 17.8, 232.5 31.5 L 232.5 83.5 C 232.5 96.5, 224.5 104.5, 213.5 109.5 C 202.5 114.5, 198.2 121.5, 199.8 135.5 L 219.8 282 C 221.2 293.5, 217.5 302.5, 206.5 310.5 C 182.5 327.5, 170.2 353.5, 168.8 393.8 L 71 393.8 C 70.8 369.5, 63.5 356.5, 47.5 348.5 C 37.5 343.5, 35.2 334.5, 38.4 322.5 L 131.5 23.5 Z';
      const slotAngles = [-32, 35, -35, -30, 32, -35];
      const posts = [0, 1, 2, 3, 4, 5].map(i => [145.6 - i * 14.3, 71.2 + i * 48.1, slotAngles[i]]);
      const nutXs = [80.5, 96.4, 112.3, 128.2, 144.1, 160.0];
      const botXs = [79.8, 95.9, 112.0, 128.1, 144.2, 160.3];
      const widths = [2.1, 1.9, 1.6, 1.4, 1.2, 1.05];
      const cols = ['#c9beb2', '#c9beb2', '#cfd4d7', '#cfd4d7', '#d8dcdf', '#d8dcdf'];

      return `
        <svg class="headstock-svg" viewBox="0 4 240 448" aria-hidden="true">
          ${[0, 1, 2, 3, 4, 5].map(i => {
            const bx = (92.6 - i * 14.08).toFixed(1), by = (48.5 + i * 48.08).toFixed(1);
            const strIdx = 5 - i;
            const isHl = (strIdx === highlightIdx);
            return `<g data-pick-str="${strIdx}" transform="translate(${bx},${by}) rotate(16.46)">
              <rect x="12.2" y="-5" width="22" height="10" fill="#a2a9ad" stroke="${ink}" stroke-width="2.1"/>
              <rect x="12.6" y="-4" width="20.5" height="4" fill="#d0d5d8"/>
              <rect x="11.5" y="-6.8" width="4.2" height="13.6" rx="1.2" fill="#c5cbce" stroke="${ink}" stroke-width="2"/>
              <polygon points="${octPts}" fill="#d2d7da"/>
              <polygon points="${octBot}" fill="#a4acb0"/>
              <polygon points="${octPts}" fill="none" stroke="${isHl ? hlColor : ink}" stroke-width="${isHl ? '3.0' : '2.4'}" stroke-linejoin="round"/>
            </g>`;
          }).join('')}
          <polygon points="71,401 168.8,401 169.8,452 70.2,452" fill="#ebb25c"/>
          <line x1="91.5" y1="401.5" x2="91.5" y2="452" stroke="#df9f42" stroke-width="1.4" opacity="0.65"/>
          <line x1="121" y1="401.5" x2="121" y2="452" stroke="#df9f42" stroke-width="1.4" opacity="0.65"/>
          <line x1="149.5" y1="401.5" x2="149.5" y2="452" stroke="#df9f42" stroke-width="1.4" opacity="0.65"/>
          <line x1="71" y1="401" x2="70.2" y2="452" stroke="${ink}" stroke-width="2.6"/>
          <line x1="168.8" y1="401" x2="169.8" y2="452" stroke="${ink}" stroke-width="2.6"/>
          <rect x="70.3" y="436" width="99.3" height="4.4" fill="#c4c2be" stroke="${ink}" stroke-width="1.8"/>
          <line x1="71.4" y1="437.3" x2="168.6" y2="437.3" stroke="#ecebe8" stroke-width="1.1"/>
          <path d="${headPath}" fill="#e89b33" stroke="${ink}" stroke-width="2.6" stroke-linejoin="round"/>
          <path d="M 120 341 C 125.5 341, 132.8 358.5, 132.8 371.5 C 132.8 380.2, 127.5 383.5, 120 383.5 C 112.5 383.5, 107.2 380.2, 107.2 371.5 C 107.2 358.5, 114.5 341, 120 341 Z" fill="#5e3e26" stroke="${ink}" stroke-width="2"/>
          <path d="M 120 344.5 C 123.5 345.5, 128.5 359, 128.5 370.5" fill="none" stroke="#785236" stroke-width="2" stroke-linecap="round"/>
          <rect x="71" y="393.5" width="97.8" height="8" fill="#f7e8c8" stroke="${ink}" stroke-width="2.2" stroke-linejoin="round"/>
          ${posts.map(([cx, cy, sa], i) => {
            const strIdx = 5 - i;
            const isHl = (strIdx === highlightIdx);
            return `<g data-pick-str="${strIdx}">
              <circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="13.2" fill="#c2c7ca" stroke="${isHl ? hlColor : ink}" stroke-width="${isHl ? '2.6' : '2.0'}"/>
              <circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="9.6" fill="#909699" stroke="${ink}" stroke-width="1.5"/>
              <circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="6.8" fill="${isHl ? hlColor : '#d0d5d8'}" stroke="${ink}" stroke-width="1.6"/>
              <g transform="translate(${cx.toFixed(1)},${cy.toFixed(1)}) rotate(${sa})"><line x1="-5.6" y1="0" x2="5.6" y2="0" stroke="${ink}" stroke-width="2.2"/></g>
            </g>`;
          }).join('')}
          ${[0, 1, 2, 3, 4, 5].map(sIdx => {
            const [px, py] = posts[5 - sIdx];
            const tx = (px + 8.0).toFixed(1), ty = (py + 1.5).toFixed(1);
            const pts = (sIdx >= 4)
              ? [[tx, ty], [sIdx === 4 ? 143.2 : 157.8, 260.5], [nutXs[sIdx], 393.5], [nutXs[sIdx], 401.5], [botXs[sIdx], 452]]
              : [[tx, ty], [nutXs[sIdx], 393.5], [nutXs[sIdx], 401.5], [botXs[sIdx], 452]];
            return strPoly(pts, widths[sIdx], cols[sIdx], ink, sIdx);
          }).join('')}
          <g>
            <rect x="138.2" y="254.2" width="24.6" height="12.6" rx="2.2" fill="#c7cdd0" stroke="${ink}" stroke-width="1.8"/>
            <rect x="144.5" y="254.2" width="12" height="12.6" fill="#aeb5b8" stroke="${ink}" stroke-width="1.4"/>
            <circle cx="150.5" cy="260.5" r="3.2" fill="#dce0e2" stroke="${ink}" stroke-width="1.4"/>
            <line x1="149.2" y1="260.5" x2="151.8" y2="260.5" stroke="${ink}" stroke-width="1.1"/>
          </g>
        </svg>
      `;
    }

    if (type === 'bass_4l') {
      const ink = '#121814';
      const cloverCenters = [[84.2, 53.0], [67.6, 131.2], [51.0, 209.4], [34.4, 287.2]];
      const cloverD = 'M 19.5 -7.5 C 13 -9, 11.2 -14.2, 10 -20.5 C 8.2 -30.5, -2.5 -36, -11.2 -31.8 C -18 -28.5, -20.2 -22, -19.2 -16.2 C -27.2 -15, -32.8 -8.5, -32.8 0 C -32.8 8.5, -27.2 15, -19.2 16.2 C -20.2 22, -18 28.5, -11.2 31.8 C -2.5 36, 8.2 30.5, 10 20.5 C 11.2 14.2, 13 9, 19.5 7.5 Z';
      const bassHead = 'M 129.2 28 C 134.2 14.2, 146.5 9, 163.5 9 L 192.5 9 C 213.5 9, 227.8 22.5, 226.5 44.5 C 225.8 56.5, 219.5 76.5, 213.5 101.5 C 206.5 130.5, 205.2 156.5, 211.5 184.5 C 218.5 215.5, 229.8 258.5, 231.5 286.5 C 232.4 301.5, 227.5 309.5, 216.5 317.5 C 196.5 332, 185.8 353, 183.2 378 L 109 378 C 108.2 363.5, 100.5 354.5, 83.5 346.5 C 66.5 338.5, 61.5 330.5, 64.2 315.5 L 129.2 28 Z';
      const bassBevel = 'M 133.5 30.2 C 138 18, 148.5 13.5, 164 13.5 L 192 13.5 C 210.2 13.5, 222.5 25.2, 221.5 44.5 C 220.8 56, 214.8 76, 208.8 101 C 201.8 130.5, 200.5 156.5, 206.8 184.5 C 213.8 215.5, 225 258.5, 226.6 286.2 C 227.3 299, 223.2 306.2, 213.2 313.8 C 193.5 328.5, 182.5 349.5, 179.5 375.5';
      const bassOutline = 'M 109 378.5 C 108.2 363.5, 100.5 354.5, 83.5 346.5 C 66.5 338.5, 61.5 330.5, 64.2 315.5 L 129.2 28 C 134.2 14.2, 146.5 9, 163.5 9 L 192.5 9 C 213.5 9, 227.8 22.5, 226.5 44.5 C 225.8 56.5, 219.5 76.5, 213.5 101.5 C 206.5 130.5, 205.2 156.5, 211.5 184.5 C 218.5 215.5, 229.8 258.5, 231.5 286.5 C 232.4 301.5, 227.5 309.5, 216.5 317.5 C 196.5 332, 185.8 353, 183.2 378.5';
      const bPosts = [[159.8, 86.4, 25], [141.6, 163.8, -32], [123.4, 241.2, 25], [105.2, 318.6, 25]];
      const nutXs = [118.8, 137.4, 156.2, 174.6];
      const botXs = [118.1, 137.2, 156.3, 175.1];
      const widths = [2.8, 2.5, 2.2, 1.9];

      return `
        <svg class="headstock-svg is-bass-svg" viewBox="0 4 240 444" aria-hidden="true">
          ${cloverCenters.map(([bx, by], i) => {
            const strIdx = 3 - i;
            const isHl = (strIdx === highlightIdx);
            return `<g data-pick-str="${strIdx}" transform="translate(${bx},${by}) rotate(13.2)">
              <path d="${cloverD}" fill="#c8ced0" stroke="${isHl ? hlColor : ink}" stroke-width="${isHl ? '3.0' : '2.5'}" stroke-linejoin="round"/>
              <path d="M -16 -15 C -23 -12.5, -28 -7, -28 0 C -28 7, -23 12.5, -16 15" fill="none" stroke="#e4e8ea" stroke-width="2" stroke-linecap="round"/>
            </g>`;
          }).join('')}
          <polygon points="109,375 183,375 184.2,448 108,448" fill="#e6a238"/>
          <line x1="109" y1="378" x2="108" y2="448" stroke="${ink}" stroke-width="2.6"/>
          <line x1="183" y1="378" x2="184.2" y2="448" stroke="${ink}" stroke-width="2.6"/>
          <rect x="108.2" y="432" width="75.7" height="4.2" fill="#c5c7c6" stroke="${ink}" stroke-width="1.8"/>
          <path d="${bassHead}" fill="#95c8a9"/>
          <path d="${bassBevel}" fill="none" stroke="#d0ead7" stroke-width="2.2" stroke-linecap="round"/>
          <path d="M 112.5 375.5 C 111.2 360.5, 103 351, 85.8 342.8 C 70.5 335.5, 66.5 328.8, 69 315.5 L 133.5 30.2" fill="none" stroke="#d0ead7" stroke-width="2" stroke-linecap="round"/>
          <path d="${bassOutline}" fill="none" stroke="${ink}" stroke-width="2.6" stroke-linejoin="round" stroke-linecap="round"/>
          ${cloverCenters.map(([bx, by], i) => `<g data-pick-str="${3 - i}" transform="translate(${bx},${by}) rotate(13.2)"><rect x="10" y="-4.8" width="28" height="9.6" rx="4.2" fill="#cfd5d7" stroke="${ink}" stroke-width="2.1"/><line x1="12.5" y1="-1.8" x2="34.5" y2="-1.8" stroke="#eef2f3" stroke-width="1.5" stroke-linecap="round"/></g>`).join('')}
          <path d="M 145.8 343.5 C 150.2 343.5, 154.2 358.5, 154.2 371.5 C 154.2 378.5, 150.8 381.2, 145.8 381.2 C 140.8 381.2, 137.4 378.5, 137.4 371.5 C 137.4 358.5, 141.4 343.5, 145.8 343.5 Z" fill="#3d3a36" stroke="${ink}" stroke-width="2"/>
          <rect x="108.6" y="388.5" width="75" height="8" fill="#f7efc8" stroke="${ink}" stroke-width="2.2" stroke-linejoin="round"/>
          ${bPosts.map(([cx, cy, sa], i) => {
            const strIdx = 3 - i;
            const isHl = (strIdx === highlightIdx);
            return `<g data-pick-str="${strIdx}">
              <circle cx="${cx}" cy="${cy}" r="18.6" fill="#c7cdcf" stroke="${isHl ? hlColor : ink}" stroke-width="${isHl ? '2.8' : '2.1'}"/>
              <circle cx="${cx}" cy="${cy}" r="14.2" fill="#8b9396" stroke="${ink}" stroke-width="1.6"/>
              <circle cx="${cx}" cy="${cy}" r="12.4" fill="none" stroke="#d4dadc" stroke-width="1.8"/>
              <circle cx="${cx}" cy="${cy}" r="10.2" fill="${isHl ? hlColor : '#bfc6c8'}" stroke="${ink}" stroke-width="1.8"/>
              <g transform="translate(${cx},${cy}) rotate(${sa})">
                <rect x="-9.4" y="-1.9" width="18.8" height="3.8" rx="0.8" fill="#7d8487" stroke="${ink}" stroke-width="1.3"/>
                <circle cx="0" cy="0" r="2.4" fill="${ink}"/>
              </g>
            </g>`;
          }).join('')}
          ${[0, 1, 2, 3].map(sIdx => {
            const [px, py] = bPosts[3 - sIdx];
            return strPoly([[(px + 13.4).toFixed(1), (py + 1).toFixed(1)], [nutXs[sIdx], 388.5], [nutXs[sIdx], 396.5], [botXs[sIdx], 448]], widths[sIdx], '#d5dadb', ink, sIdx);
          }).join('')}
          <g>
            <circle cx="165.2" cy="263.8" r="15.2" fill="#c6ccce" stroke="${ink}" stroke-width="2"/>
            <circle cx="165.2" cy="263.8" r="10.4" fill="#b4bbbe" stroke="${ink}" stroke-width="1.4"/>
            <circle cx="165.2" cy="263.8" r="4.8" fill="#aeb5b8" stroke="${ink}" stroke-width="1.6"/>
          </g>
        </svg>
      `;
    }

    // Ukulele 2L·2R (4-A)
    const ink = '#2a1408';
    const ukePeg = (yc, bcx, sx1, isRight, strIdx) => {
      const rx = 16.2, ry = 21.6, cx = bcx + rx - 1.2, sw = sx1 - cx + 8;
      const shD = `M ${(bcx + 2).toFixed(1)} ${(yc - ry + 1.8).toFixed(1)} A ${rx} ${ry} 0 0 1 ${(bcx + 1).toFixed(1)} ${(yc + ry - 1.5).toFixed(1)} A ${(rx * 0.85).toFixed(1)} ${(ry * 0.92).toFixed(1)} 0 0 0 ${(bcx + 2).toFixed(1)} ${(yc - ry + 1.8).toFixed(1)} Z`;
      const isHl = (strIdx === highlightIdx);
      const tf = isRight ? ' transform="translate(240,0) scale(-1,1)"' : '';
      return `<g data-pick-str="${strIdx}"${tf}>
        <rect x="${(cx + 3.8).toFixed(1)}" y="${(yc - 5.2).toFixed(1)}" width="${sw.toFixed(1)}" height="10.4" fill="#9ea5a9" stroke="${ink}" stroke-width="2.1"/>
        <rect x="${(cx + 4.2).toFixed(1)}" y="${(yc - 4.2).toFixed(1)}" width="${(sw - 1).toFixed(1)}" height="4.2" fill="#cfd5d8"/>
        <rect x="${cx.toFixed(1)}" y="${(yc - 7.5).toFixed(1)}" width="4.5" height="15" rx="1.5" fill="#c2c8cb" stroke="${ink}" stroke-width="2"/>
        <ellipse cx="${bcx}" cy="${yc}" rx="${rx}" ry="${ry}" fill="#f4ebd0"/>
        <path d="${shD}" fill="#e4d5b2"/>
        <ellipse cx="${(bcx - 4.2).toFixed(1)}" cy="${(yc - 6).toFixed(1)}" rx="6.5" ry="9.5" fill="#fdfaf0"/>
        <ellipse cx="${bcx}" cy="${yc}" rx="${rx}" ry="${ry}" fill="none" stroke="${isHl ? hlColor : ink}" stroke-width="${isHl ? '3.1' : '2.5'}"/>
      </g>`;
    };
    const ukeHead = 'M 120 7.5 C 96.5 7.5, 83.5 30.8, 49.5 31.2 C 44.2 31.3, 42.6 33.8, 43.8 39.8 C 51.5 78.5, 54.5 122, 53.5 162 C 53 183.5, 51.2 199.5, 50.2 212.5 C 49.7 218.5, 51.5 222.5, 55.8 226.5 C 67.5 237.5, 74 252.5, 75.5 272.2 L 164.5 272.2 C 166 252.5, 172.5 237.5, 184.2 226.5 C 188.5 222.5, 190.3 218.5, 189.8 212.5 C 188.8 199.5, 187 183.5, 186.5 162 C 185.5 122, 188.5 78.5, 196.2 39.8 C 197.4 33.8, 195.8 31.3, 190.5 31.2 C 156.5 30.8, 143.5 7.5, 120 7.5 Z';
    const leftGrain = 'M 79 23.8 C 69.5 28.5, 60.5 31, 49.5 31.2 C 44.2 31.3, 42.6 33.8, 43.8 39.8 C 51.5 78.5, 54.5 122, 53.5 162 C 53 183.5, 51.2 199.5, 50.2 212.5 C 49.7 218.5, 51.5 222.5, 55.8 226.5 C 67.5 237.5, 74 252.5, 75.5 272.2 L 86 272.2 C 81.5 188, 84.5 102, 79 23.8 Z';
    const rightGrain = 'M 136 11.8 C 145.5 19.5, 156.5 28.5, 174 30.5 C 168.5 105, 172 188, 164.5 272.2 L 140 272.2 C 127 188, 129 102, 136 11.8 Z';
    const uPosts = [[81.8, 183.8], [78.8, 93.2], [161.2, 93.2], [158.2, 183.8]];
    const uNutXs = [85.8, 108.6, 131.4, 154.2];
    const uBotXs = [84.9, 108.3, 131.7, 155.1];
    const uWidths = [1.8, 2.1, 1.9, 1.6];

    return `
      <svg class="headstock-svg is-uke-svg" viewBox="0 3 240 369" aria-hidden="true">
        ${ukePeg(88.5, 22.8, 50.0, false, 1)}
        ${ukePeg(88.5, 22.8, 50.0, true, 2)}
        ${ukePeg(178.2, 25.4, 54.0, false, 0)}
        ${ukePeg(178.2, 25.4, 54.0, true, 3)}
        <polygon points="75.5,283 164.5,283 166.7,372 73.3,372" fill="#503730"/>
        <polygon points="75.5,283 82.5,283 80.7,372 73.3,372" fill="#3f2b25"/>
        <polygon points="157.5,283 164.5,283 166.7,372 159.3,372" fill="#3f2b25"/>
        <line x1="75.5" y1="283" x2="73.3" y2="372" stroke="${ink}" stroke-width="2.6"/>
        <line x1="164.5" y1="283" x2="166.7" y2="372" stroke="${ink}" stroke-width="2.6"/>
        <rect x="74.2" y="338.2" width="91.6" height="4" fill="#c0c5c8" stroke="${ink}" stroke-width="1.8"/>
        <line x1="75.4" y1="339.4" x2="164.6" y2="339.4" stroke="#eef1f2" stroke-width="1.1"/>
        <path d="${ukeHead}" fill="#d68d37"/>
        <path d="${leftGrain}" fill="#c67c2b" opacity="0.5"/>
        <path d="${rightGrain}" fill="#c67c2b" opacity="0.42"/>
        <path d="M 47.2 35.2 C 79.5 34.5, 96.5 11.5, 120 11.5 C 143.5 11.5, 160.5 34.5, 192.8 35.2" fill="none" stroke="#eab063" stroke-width="2.2" stroke-linecap="round"/>
        <path d="${ukeHead}" fill="none" stroke="${ink}" stroke-width="2.6" stroke-linejoin="round"/>
        <path d="M 120 30.5 C 126.8 37.5, 126.8 48, 120 55.2 C 113.2 48, 113.2 37.5, 120 30.5 Z" fill="#f8f0d6" stroke="${ink}" stroke-width="1.9" stroke-linejoin="round"/>
        <path d="M 98.8 47.5 C 108.5 47.2, 115.8 53.5, 116.8 64.2 C 106.5 64, 99.8 57.5, 98.8 47.5 Z" fill="#f8f0d6" stroke="${ink}" stroke-width="1.9" stroke-linejoin="round"/>
        <path d="M 141.2 47.5 C 131.5 47.2, 124.2 53.5, 123.2 64.2 C 133.5 64, 140.2 57.5, 141.2 47.5 Z" fill="#f8f0d6" stroke="${ink}" stroke-width="1.9" stroke-linejoin="round"/>
        <rect x="75.5" y="272" width="89" height="11.2" fill="#f9f1da" stroke="${ink}" stroke-width="2.2" stroke-linejoin="round"/>
        <line x1="77.2" y1="280.4" x2="162.8" y2="280.4" stroke="#e5d7b7" stroke-width="2"/>
        ${uPosts.map(([cx, cy], idx) => {
          const isHl = (idx === highlightIdx);
          return `<g data-pick-str="${idx}">
            <circle cx="${cx}" cy="${cy}" r="13.6" fill="#a8b0b4" stroke="${isHl ? hlColor : ink}" stroke-width="${isHl ? '2.7' : '2.1'}"/>
            <circle cx="${cx}" cy="${(cy - 0.8).toFixed(1)}" r="10.2" fill="#d0d6d9" stroke="${ink}" stroke-width="1.6"/>
            <circle cx="${cx}" cy="${(cy - 0.8).toFixed(1)}" r="7.4" fill="none" stroke="#f7eed2" stroke-width="2"/>
            <circle cx="${cx}" cy="${(cy - 0.8).toFixed(1)}" r="5.6" fill="${isHl ? hlColor : '#c6cdd0'}" stroke="${ink}" stroke-width="1.6"/>
          </g>`;
        }).join('')}
        ${uPosts.map(([cx, cy], i) => {
          const tx = i < 2 ? (cx + 6.4).toFixed(1) : (cx - 6.4).toFixed(1);
          return strPoly([[tx, (cy - 0.5).toFixed(1)], [uNutXs[i], 272], [uNutXs[i], 283.2], [uBotXs[i], 372]], uWidths[i], '#fbf3da', ink, i);
        }).join('')}
      </svg>
    `;
  }

  let lastStringsDomSig = '';
  let lastBasicScaleSig = '';
  let lastProScaleSig = '';

  function computeStringsDomSig(info, isWideLandscape) {
    const pKey = info.presetKey || '';
    const count = info.strings.length;
    const isBasic = (state.appMode === 'basic');
    const greenOn = isBasic ? Boolean(state.basicGreenString) : Boolean(state.proGreenString);
    const tunedMap = (greenOn && pKey && state.tunedStringsByPreset[pKey]) || null;
    let strParts = '';
    for (let i = 0; i < count; i++) {
      const s = info.strings[i];
      const sh = info.isFreeCustom ? getFreeEditTempShift(s) : getStringSemitoneShift(pKey, i);
      const td = (tunedMap && tunedMap[i]) ? 1 : 0;
      strParts += `${s.num}:${s.midi}:${s.centsOffset || 0}:${s.alias || ''}:${sh}:${td};`;
    }
    const lowWarn = (state.resolvedMode !== 'POLY' && state.showLowHzWarn && !isExternalLineProfileActive() && state.targetFreq < 55.0) ? 1 : 0;
    if (isBasic) {
      return `B|${state.lang}|${pKey}|${info.headstock}|${state.basicModel}|${state.basicNaming}|${state.basicAccMode}|${state.basicShowOctave ? 1 : 0}|${state.basicShowStrNum ? 1 : 0}|${state.autoString ? 1 : 0}|${state.resolvedMode}|${state.selectedStrIdx}|${state.pitchEditOpen ? 1 : 0}|${strParts}`;
    }
    const chrFreqKey = (count === 0 && !state.showChromaticBar) ? state.targetFreq.toFixed(2) : '';
    return `P|${state.lang}|${pKey}|${info.instName}|${info.tuneName || ''}|${info.layout || ''}|${info.isFreeCustom ? 1 : 0}|${info.isLiveCustom ? 1 : 0}|${isWideLandscape ? 1 : 0}|${state.naming}|${state.accMode}|${state.whiteMode}|${state.proTranspose}|${state.chromaticOctave}|${state.showChromaticBar ? 1 : 0}|${state.chrOctPopOpen ? 1 : 0}|${state.detectedMidi}|${chrFreqKey}|${state.autoString ? 1 : 0}|${state.resolvedMode}|${state.selectedStrIdx}|${state.pitchEditOpen ? 1 : 0}|${state.pedScope}|${state.addDirection}|${state.stringOrder}|${state.showCFMarkers ? 1 : 0}|${lowWarn}|${strParts}`;
  }

  function renderHeadstockOrProStrings() {
    const info = getActivePresetInfo();
    const vwCheck = window.innerWidth, vhCheck = window.innerHeight;
    const wideCheck = (vwCheck >= 700 && vhCheck <= 530) || (vwCheck >= 760 && (vwCheck / Math.max(1, vhCheck)) >= 1.18);
    const nextDomSig = computeStringsDomSig(info, wideCheck);
    if (nextDomSig === lastStringsDomSig) {
      if (state.appMode === 'basic') {
        syncBasicResponsiveScale();
        if (state.pitchEditOpen) renderPitchEditDock();
      } else {
        syncProElasticLayout();
        renderPitchEditDock();
      }
      return;
    }
    lastStringsDomSig = nextDomSig;

    if (state.appMode === 'basic') {
      const ws = document.getElementById('basicWorkspace');
      const host = document.getElementById('headstockContainer');
      const pitchCtrl = document.getElementById('basicPitchControls');
      const stepperEl = document.getElementById('basicPitchStepper');
      const resetBtn = document.getElementById('btnBasicResetStrings');

      if (state.pitchEditOpen) closePitchEditDock();

      const basicInstBtn = document.getElementById('btnBasicPresetTrigger');
      const basicModBadge = document.getElementById('basicPresetModBadge');

      const mounted = state.basicModel.startsWith('clip-') && Boolean(clipSeats[info.headstock]);
      ws.classList.toggle('mounted', mounted);
      if (info.headstock === 'none' || info.strings.length === 0) {
        ws.classList.add('is-chromatic');
        host.className = 'headstock-anchor';
        host.innerHTML = '';
        pitchCtrl.classList.add('hidden');
        resetBtn.classList.add('hidden');
        basicInstBtn.classList.remove('is-modified-m2');
        basicModBadge.hidden = true;
        return;
      }
      ws.classList.remove('is-chromatic');
      pitchCtrl.classList.remove('hidden');

      const canStepString = (!state.autoString && state.resolvedMode !== 'POLY');
      stepperEl.classList.toggle('is-disabled', !canStepString);
      stepperEl.setAttribute('aria-disabled', String(!canStepString));

      const dirty = hasAnySemitoneShift(info.presetKey, info.strings.length);
      resetBtn.classList.toggle('hidden', !dirty);
      basicInstBtn.classList.toggle('is-modified-m2', dirty);
      basicModBadge.hidden = !dirty;

      const hlIdx = canStepString ? state.selectedStrIdx : -1;
      host.className = 'headstock-anchor' + (info.headstock === 'bass_4l' ? ' is-bass' : '');

      if (info.headstock === 'gtr_3x3') {
        // viewBox="0 4 240 444": kidney peg centers yc=[79.8, 151.9, 224.0] for left [2,1,0] & right [3,4,5]
        const vbY0 = 4, vbH = 444;
        host.innerHTML = `
          <div class="headstock-assembly">
            ${buildBasicStrPillHTML(info, 2, 'left', (79.8 - vbY0) / vbH * 100)}
            ${buildBasicStrPillHTML(info, 1, 'left', (151.9 - vbY0) / vbH * 100)}
            ${buildBasicStrPillHTML(info, 0, 'left', (224.0 - vbY0) / vbH * 100)}
            ${buildHeadstockSVG('gtr_3x3', hlIdx)}
            ${buildBasicStrPillHTML(info, 3, 'right', (79.8 - vbY0) / vbH * 100)}
            ${buildBasicStrPillHTML(info, 4, 'right', (151.9 - vbY0) / vbH * 100)}
            ${buildBasicStrPillHTML(info, 5, 'right', (224.0 - vbY0) / vbH * 100)}
          </div>
        `;
      } else if (info.headstock === 'uke_2x2') {
        // viewBox="0 3 240 369": left pegs yc=[88.5, 178.2], right pegs yc=[88.5, 178.2]
        const vbY0 = 3, vbH = 369;
        host.innerHTML = `
          <div class="headstock-assembly">
            ${buildBasicStrPillHTML(info, 1, 'left', (88.5 - vbY0) / vbH * 100)}
            ${buildBasicStrPillHTML(info, 0, 'left', (178.2 - vbY0) / vbH * 100)}
            ${buildHeadstockSVG('uke_2x2', hlIdx)}
            ${buildBasicStrPillHTML(info, 2, 'right', (88.5 - vbY0) / vbH * 100)}
            ${buildBasicStrPillHTML(info, 3, 'right', (178.2 - vbY0) / vbH * 100)}
          </div>
        `;
      } else if (info.headstock === 'bass_4l') {
        // viewBox="0 4 240 444": cloverCenters by=[53.0, 131.2, 209.4, 287.2] for strIdx=[3, 2, 1, 0]
        const vbY0 = 4, vbH = 444;
        const pegYs = [[3, 53.0], [2, 131.2], [1, 209.4], [0, 287.2]];
        host.innerHTML = `
          <div class="headstock-assembly">
            ${pegYs.map(([idx, py]) => buildBasicStrPillHTML(info, idx, 'left', (py - vbY0) / vbH * 100)).join('')}
            ${buildHeadstockSVG('bass_4l', hlIdx)}
          </div>
        `;
      } else {
        // Default Guitar 6-Inline: viewBox="0 4 240 448": by = 48.5 + i * 48.08 for strIdx = 5 - i
        const vbY0 = 4, vbH = 448;
        host.innerHTML = `
          <div class="headstock-assembly">
            ${[0, 1, 2, 3, 4, 5].map(i => buildBasicStrPillHTML(info, 5 - i, 'left', (48.5 + i * 48.08 - vbY0) / vbH * 100, 'is-6l-pill')).join('')}
            ${buildHeadstockSVG('gtr_6l', hlIdx)}
          </div>
        `;
      }
      if (state.chrOctPopOpen) state.chrOctPopOpen = false;
      lastTunedDomSig = '';
      if (mounted) installClip(host.querySelector('.headstock-svg'), info.headstock);
      wireStringBoxes(host);
      syncBasicResponsiveScale();
      if (state.pitchEditOpen) renderPitchEditDock();
      return;
    }

    // PRO MODE (M1-A + S1): Checkbox Chromatic + [- NS +] Instant Custom (0..49) + 7x7 Grid + Harp C/F Marks
    const proHead = document.getElementById('proStringsHead');
    const proRow = document.getElementById('proStringsRow');
    const proReset = document.getElementById('btnProResetStrings');
    const proSaveFree = document.getElementById('btnProSaveFreeCustom');
    const proEdit = document.getElementById('btnProPitchEdit');
    const proChrAddBtn = document.getElementById('btnProChrAddStr');
    const proShow12Btn = document.getElementById('btnProShow12Bar');
    const proChrBtn = document.getElementById('btnProChromatic');
    const proOctAnchor = document.getElementById('proChrOctAnchor');
    const proOctWrap = document.getElementById('proChrOctControls');
    const proStrStepper = document.getElementById('proStrStepper');
    const proQuickSemi = document.getElementById('proQuickSemiWrap');
    const strCntBadge = document.getElementById('proStrCountBadge');
    const btnStrRem = document.getElementById('btnProStrRemove');
    const btnStrAdd = document.getElementById('btnProStrAdd');
    const proPresetTrigger = document.getElementById('btnOpenProPresets');
    const proModBadge = document.getElementById('proPresetModBadge');

    const count = info.strings.length;
    const isProChr = (count === 0);
    proChrBtn.classList.toggle('is-chr-checked', isProChr);
    if (proHead) proHead.classList.toggle('is-chr-3col', isProChr);

    proStrStepper.classList.toggle('hidden', isProChr);
    if (proQuickSemi) {
      proQuickSemi.classList.toggle('hidden', isProChr);
      const canInstantSemi = count === 1 || !state.autoString || state.pitchEditOpen;
      proQuickSemi.classList.toggle('is-idle-hint', !isProChr && !canInstantSemi);
    }
    if (proChrAddBtn) proChrAddBtn.classList.toggle('hidden', !isProChr);

    strCntBadge.textContent = t('fmtCountStrCompact', { count });
    const visAddSide = getProVisualAddSide();
    const dirLeftIc = document.getElementById('proStrDirLeftIc');
    const dirRightIc = document.getElementById('proStrDirRightIc');
    const btnDirToggle = document.getElementById('btnProStrDirToggle');
    if (dirLeftIc && dirRightIc) {
      dirLeftIc.className = 'pro-dir-chev ' + (visAddSide === 'left' ? 'is-on' : 'is-ghost');
      dirRightIc.className = 'pro-dir-chev ' + (visAddSide === 'right' ? 'is-on' : 'is-ghost');
    }
    if (btnDirToggle) {
      btnDirToggle.dataset.activeSide = visAddSide;
      const endRole = getProAddDirRoleText(info.strings);
      const sideRole = (visAddSide === 'left') ? t('sideLeftEnd') : t('sideRightEnd');
      const tip = t('tipDirToggleDynamic', { side: sideRole, role: endRole });
      btnDirToggle.title = tip;
      btnDirToggle.setAttribute('aria-label', tip);
    }
    if (proReset) {
      const rTip = t('tipResetStrAndTuning');
      proReset.title = rTip;
      proReset.setAttribute('aria-label', rTip);
    }
    if (proSaveFree) {
      const sTip = t('tipSaveFreeCustom');
      proSaveFree.title = sTip;
      proSaveFree.setAttribute('aria-label', sTip);
    }
    btnStrRem.disabled = isProChr || (count <= 1 && !info.isFreeCustom);
    btnStrAdd.disabled = (count >= 49);

    const proDirty = !isProChr && !info.isFreeCustom && (Boolean(info.isLiveCustom) || hasAnySemitoneShift(info.presetKey, count));
    proPresetTrigger.classList.toggle('is-modified-m2', proDirty);
    proModBadge.hidden = !proDirty;

    if (isProChr) {
      const transKeyLabel = state.proTranspose === 'Bb' ? ' · B♭' : state.proTranspose === 'Eb' ? ' · E♭' : state.proTranspose === 'F' ? ' · F' : '';
      document.getElementById('proPresetBtnLabel').textContent =
        t('lblSelectPresetBtn', { key: transKeyLabel });
    } else {
      document.getElementById('proPresetBtnLabel').textContent = info.tuneName
        ? `${info.instName} · ${info.tuneName}`
        : info.instName;
    }

    // Dedicated Low-Hz (< 55Hz) Badge directly above TARGET/DETECTED Hz (hidden in POLY mode)
    const lowHzBadge = document.getElementById('proLowHzBadge');
    if (lowHzBadge) {
      const shouldWarnLow = state.resolvedMode !== 'POLY' && state.showLowHzWarn && !isExternalLineProfileActive() && state.targetFreq < 55.0;
      lowHzBadge.hidden = !shouldWarnLow;
    }

    proShow12Btn.classList.toggle('hidden', !isProChr);
    proShow12Btn.setAttribute('aria-pressed', String(Boolean(state.showChromaticBar)));

    if (isProChr) {
      proReset.classList.add('hidden');
      proReset.classList.remove('is-slot-invisible');
      if (proSaveFree) proSaveFree.classList.add('hidden');
      proEdit.classList.add('hidden');
      proEdit.classList.remove('is-editing');
      if (state.pitchEditOpen) closePitchEditDock();

      const show12Bar = Boolean(state.showChromaticBar);

      const transSemi = getActiveTranspositionSemi(info);
      proOctAnchor.classList.remove('hidden');
      proOctWrap.classList.toggle('is-oct-subtle', !show12Bar && !state.chrOctPopOpen);
      proOctWrap.classList.toggle('is-pop-open', Boolean(state.chrOctPopOpen));
      document.getElementById('proChrOctLabel').textContent = `Oct ${state.chromaticOctave}`;
      const lowestOctave = getWrittenOctave(12, transSemi);
      const highestOctave = getWrittenOctave(108, transSemi);
      document.getElementById('btnProChrOctDown').disabled = state.chromaticOctave <= lowestOctave;
      document.getElementById('btnProChrOctUp').disabled = state.chromaticOctave >= highestOctave;
      const btnOctCenter = document.getElementById('btnProChrOctCenter');
      const octPop = document.getElementById('proChrOctPopover');
      btnOctCenter.setAttribute('aria-expanded', String(Boolean(state.chrOctPopOpen)));
      octPop.hidden = !state.chrOctPopOpen;
      if (state.chrOctPopOpen) {
        document.getElementById('lblProOctPopTitle').textContent = t('lblSelectOctave');
        const octGrid = document.getElementById('proChrOctGrid');
        octGrid.innerHTML = '';
        for (let o = 0; o <= 8; o++) {
          const minC = (o + 1) * 12 + transSemi;
          const maxC = (o + 1) * 12 + 11 + transSemi;
          const first = Math.max(12, minC);
          const last = Math.min(108, maxC);
          const octHasValidNote = first <= last;
          let noteRange = '–';
          if (octHasValidNote) {
            noteRange = formatNote(first - transSemi).full;
            if (last !== first) noteRange += '–' + formatNote(last - transSemi).full;
          }
          const cell = document.createElement('button');
          cell.type = 'button';
          cell.className = 'pro-oct-cell font-mono-num' + (o === state.chromaticOctave ? ' is-current' : '');
          cell.disabled = !octHasValidNote;
          cell.innerHTML = `<span class="oct-n">${o}</span><span class="oct-s">${escapeMarkup(noteRange)}</span>`;
          cell.addEventListener('click', (ev) => {
            ev.stopPropagation();
            setChromaticOctave(o, true);
          });
          octGrid.appendChild(cell);
        }
        requestAnimationFrame(positionProOctPopover);
      }

      proRow.style.removeProperty('--pro-cols');
      proRow.innerHTML = '';

      const curWrittenMidi = state.detectedMidi - transSemi;

      if (!show12Bar) {
        proRow.className = 'pro-strings-row is-chr-single';
        const concertFp = formatNote(state.detectedMidi);
        const writtenFp = formatNote(curWrittenMidi);
        const transInfo = transSemi !== 0
          ? t('chrTransWrittenConcert', { written: `${writtenFp.name}${writtenFp.octave}`, concert: `${concertFp.name}${concertFp.octave}` })
          : t('chrRefOctHint', { oct: state.chromaticOctave, note: `${writtenFp.name}${writtenFp.octave}` });
        proRow.innerHTML = `
          <div class="pro-chr-compact-bar">
            <span>${escapeMarkup(transInfo)}</span>
            <span class="font-mono-num" style="color:#38bdf8; font-weight:800;">${state.targetFreq.toFixed(2)} Hz</span>
          </div>
        `;
        syncProElasticLayout();
        return;
      }

      proRow.className = 'pro-strings-row is-chr-grid';
      for (let pc = 0; pc < 12; pc++) {
        const writtenMidi = (state.chromaticOctave + 1) * 12 + pc;
        const concertMidi = writtenMidi + transSemi;
        const outOfRange = (concertMidi < 12 || concertMidi > 108);
        const fp = formatNote(writtenMidi);
        const isMatch = !outOfRange && curWrittenMidi === writtenMidi;
        const isLockedSel = !state.autoString && isMatch;
        const isAutoLive = state.autoString && isMatch;
        const stateCls = outOfRange
          ? 'is-chr-disabled'
          : (isLockedSel ? 'is-selected' : (isAutoLive ? 'is-chr-live' : ''));
        const col = document.createElement('div');
        col.className = 'pro-str-col';
        const btnTitle = outOfRange ? t('tipOutOfRange') : t('tipTapLockNote');
        col.innerHTML = `
          <button type="button" class="pro-str-box ${stateCls}" ${outOfRange ? 'disabled' : ''} title="${btnTitle}">${escapeMarkup(fp.name)}<sub>${fp.octave}</sub></button>
        `;
        if (!outOfRange) {
          col.querySelector('button').addEventListener('click', () => {
            playClick();
            if (!state.autoString && isMatch) {
              state.autoString = true;
            } else {
              state.detectedMidi = concertMidi;
              state.autoString = false;
            }
            recalcPitch();
            if (!state.droneOn && state.inputSource === 'sim') playPluck(state.detectedFreq);
            syncUI();
          });
        }
        proRow.appendChild(col);
      }
      syncProElasticLayout();
      return;
    }

    if (state.chrOctPopOpen) state.chrOctPopOpen = false;
    proOctAnchor.classList.add('hidden');
    proEdit.classList.remove('hidden');
    proEdit.classList.toggle('is-editing', state.pitchEditOpen);

    if (info.isFreeCustom) {
      proReset.classList.add('hidden');
      proReset.classList.remove('is-slot-invisible');
      if (proSaveFree) proSaveFree.classList.remove('hidden');
    } else {
      if (proSaveFree) proSaveFree.classList.add('hidden');
      const dirty = Boolean(info.isLiveCustom) || hasAnySemitoneShift(info.presetKey, count);
      proReset.classList.remove('hidden');
      proReset.classList.toggle('is-slot-invisible', !dirty);
      proReset.tabIndex = dirty ? 0 : -1;
      proReset.setAttribute('aria-hidden', String(!dirty));
    }

    const isKalimbaSym = (info.layout === 'kalimba_sym' && count >= 6);
    const kalCenterIdx = isKalimbaSym ? Math.max(0, info.strings.findIndex(x => x.num === 1)) : 0;
    const vwNow = window.innerWidth, vhNow = window.innerHeight;
    const isWideLandscape = (vwNow >= 700 && vhNow <= 530) || (vwNow >= 760 && (vwNow / Math.max(1, vhNow)) >= 1.18);

    let cols = 6;
    if (isWideLandscape) {
      cols = count <= 10 ? count : (count <= 20 ? Math.ceil(count / 2) : (count <= 30 ? 10 : 12));
    } else {
      if (count <= 7) cols = count;
      else if (count === 8) cols = 4;
      else if (count <= 10) cols = 5;
      else if (count <= 12) cols = 6;
      else cols = 7;
    }

    const denseCls = count > 21 ? ' is-dense-hi' : (count > 10 ? ' is-dense-md' : '');
    if (isKalimbaSym) {
      proRow.className = 'pro-strings-row is-kalimba-sym' + (count >= 19 ? ' is-kalimba-dense' : '');
      proRow.style.removeProperty('--pro-cols');
      proRow.style.setProperty('--kalimba-cols', String(count + 1));
    } else {
      proRow.className = `pro-strings-row${denseCls}`;
      proRow.style.removeProperty('--kalimba-cols');
      proRow.style.setProperty('--pro-cols', String(cols));
    }

    const useCFMarkers = Boolean(state.showCFMarkers);
    const compactInsideIdx = (count > 10 && !isKalimbaSym);

    proRow.innerHTML = info.strings.map((s, idx) => {
      const shift = info.isFreeCustom ? 0 : getStringSemitoneShift(info.presetKey, idx);
      const dispShift = info.isFreeCustom ? getFreeEditTempShift(s) : shift;
      const effMidi = s.midi + shift;
      const fp = formatNote(effMidi, dispShift === 0 ? (s.alias || '') : '');
      const heatVars = getSemitoneHeatmapVars(dispShift);
      const isSel = (idx === state.selectedStrIdx && (!state.autoString || (state.pitchEditOpen && state.pedScope !== 'all')));

      let gridPlacement = '';
      let extraBoxCls = '';
      if (isKalimbaSym) {
        const gRow = ((Math.abs(idx - kalCenterIdx) % 2) === 0) ? 2 : 1;
        const gColStart = idx + 1;
        gridPlacement = `grid-row:${gRow}; grid-column:${gColStart} / span 2;`;
        if (s.num === 1) extraBoxCls += ' is-kalimba-center';
      }
      if (useCFMarkers && dispShift === 0) {
        extraBoxCls += getCFMarkerClass(effMidi, s.alias || '');
      }

      const proDone = (state.proGreenString && isStringMarkedTuned(info.presetKey, idx));
      return `
        <div class="pro-str-col${proDone ? ' is-tuned-col' : ''}" style="${gridPlacement}">
          ${compactInsideIdx ? '' : `<span class="pro-str-num-outside font-mono-num">${s.num}</span>`}
          <button type="button" class="pro-str-box${extraBoxCls} ${isSel ? 'is-selected' : ''}${proDone ? ' is-tuned-done' : ''}" data-pick-str="${idx}" style="${heatVars}">
            ${compactInsideIdx ? `<span class="s-in-idx font-mono-num">${s.num}</span>` : ''}
            <span>${escapeMarkup(fp.name)}<sub>${fp.octave}</sub></span>
          </button>
        </div>
      `;
    }).join('');

    lastTunedDomSig = '';
    wireStringBoxes(proRow);
    syncProElasticLayout();
    renderPitchEditDock();
  }

  function wireStringBoxes(container) {
    container.querySelectorAll('[data-pick-str]').forEach(btn => {
      btn.addEventListener('click', () => {
        playClick();
        const idx = parseInt(btn.dataset.pickStr, 10);
        if (state.pitchEditOpen) {
          resetPedRulerMotion();
          state.selectedStrIdx = idx;
          state.pedScope = 'single';
          state.autoString = false;
          if (state.tuneMode !== 'MONO') {
            state.tuneMode = 'MONO';
            state.resolvedMode = 'MONO';
          }
          recalcPitch();
          playPluck(state.targetFreq);
          syncUI();
          return;
        }
        if (state.selectedStrIdx === idx && !state.autoString && state.tuneMode === 'MONO') {
          state.autoString = true;
        } else {
          state.selectedStrIdx = idx;
          state.autoString = false;
          if (state.tuneMode !== 'MONO') {
            state.tuneMode = 'MONO';
            state.resolvedMode = 'MONO';
          }
        }
        recalcPitch();
        if (state.inputSource === 'sim') playPluck(state.detectedFreq);
        syncUI();
      });
    });
  }

  // ======================================================================
  // 9. P1 Pitch Edit Dock ([Single String | All Strings] + Touch-Scroll Ruler)
  // ======================================================================
  const pitchDock = document.getElementById('pitchEditDock');
  const rulerCanvas = document.getElementById('pedRulerCanvas');
  // Older WebViews lack roundRect(). Both canvases use one scalar radius.
  // Keep the fallback local to these contexts and leave the native path intact.
  function drawingContext(element) {
    const context = element.getContext('2d');
    if (context && typeof context.roundRect !== 'function') {
      context.roundRect = function (x, y, w, h, radius) {
        const left = Math.min(x, x + w), right = Math.max(x, x + w);
        const top = Math.min(y, y + h), bottom = Math.max(y, y + h);
        const r = Math.min(radius, (right - left) / 2, (bottom - top) / 2);
        this.moveTo(left + r, top);
        this.arcTo(right, top, right, bottom, r);
        this.arcTo(right, bottom, left, bottom, r);
        this.arcTo(left, bottom, left, top, r);
        this.arcTo(left, top, right, top, r);
        this.closePath();
      };
    }
    return context;
  }

  const rulerCtx = drawingContext(rulerCanvas);

  function getFreeEditBaseMidi(strObj) {
    if (!strObj) return 57;
    if (!state.pitchEditOpen || !state.pitchEditFreeBaseMap) return strObj.midi;
    const baseM = state.pitchEditFreeBaseMap[strObj.num];
    return typeof baseM === 'number' ? baseM : strObj.midi;
  }

  function getFreeEditTempShift(strObj) {
    if (!strObj || !state.pitchEditOpen || !state.pitchEditFreeBaseMap) return 0;
    return strObj.midi - getFreeEditBaseMidi(strObj);
  }

  function syncGlobalShiftIfUniform(info) {
    if (!info || info.strings.length <= 1) return;
    const shifts = info.strings.map((st, idx) =>
      info.isFreeCustom ? getFreeEditTempShift(st) : getStringSemitoneShift(info.presetKey, idx)
    );
    const first = shifts[0];
    if (shifts.every(v => v === first)) {
      if (info.isFreeCustom) {
        if (state.pitchEditOpen) state.pitchEditFreeGlobalShift = first;
      } else {
        setPresetGlobalShift(info.presetKey, first);
      }
    }
  }

  function getAllStringShiftSummary(info) {
    const count = info.strings.length;
    if (!count) return { uniform: true, val: 0, label: 'STD' };
    const gVal = info.isFreeCustom
      ? (state.pitchEditOpen ? (state.pitchEditFreeGlobalShift || 0) : 0)
      : getPresetGlobalShift(info.presetKey);
    const shifts = info.strings.map((st, idx) =>
      info.isFreeCustom ? getFreeEditTempShift(st) : getStringSemitoneShift(info.presetKey, idx)
    );
    const hasIndivDiff = shifts.some(v => v !== gVal);
    let coreTag;
    if (gVal === 0) {
      coreTag = info.isFreeCustom ? t('tagBaseZero') : t('tagStdZero');
    } else if (gVal === -1) {
      coreTag = '-1 (Half♭)';
    } else if (gVal === -2) {
      coreTag = '-2 (Whole♭)';
    } else if (gVal > 0) {
      coreTag = `+${gVal} (Capo ${gVal})`;
    } else {
      coreTag = `${gVal}`;
    }
    const suffix = hasIndivDiff ? t('tagIndivSuffix') : '';
    return {
      uniform: !hasIndivDiff,
      val: gVal,
      label: coreTag + suffix
    };
  }

  function stepAllStringsSemitone(delta, withRulerGlide = true) {
    const info = getActivePresetInfo();
    const count = info.strings.length;
    if (!count || delta === 0) return false;

    if (info.isFreeCustom) {
      ensureFreeCustomMutableStrings();
      const canMoveFree = state.liveCustomStrings.every(st => (st.midi + delta) >= 12 && (st.midi + delta) <= 108);
      if (!canMoveFree) {
        playClick();
        showToast(t('toastFullRangeLimit'));
        return false;
      }
      if (withRulerGlide && state.pitchEditOpen) pedVisualOffset += delta;
      state.liveCustomStrings.forEach(st => { st.midi += delta; });
      if (state.pitchEditOpen) state.pitchEditFreeGlobalShift = (state.pitchEditFreeGlobalShift || 0) + delta;
      recalcPitch();
      const nextInfo = getActivePresetInfo();
      const fSum = getAllStringShiftSummary(nextInfo);
      playClick(state.pitchEditOpen && fSum.val === 0);
      if (state.inputSource === 'sim' && !state.tunerMuted) {
        const a4 = getEffectiveA4();
        info.strings.slice(0, 6).forEach((st, i) => {
          const updated = state.liveCustomStrings.find(x => x.num === st.num);
          if (updated) setTimeout(() => playPluck(midiToFreq(updated.midi, a4, 0)), i * 28);
        });
      }
      renderHeadstockOrProStrings();
      if (withRulerGlide && state.pitchEditOpen) animatePedOffsetToZero(PED_GLIDE_MS);
      return true;
    }

    const isBasicMode = (state.appMode === 'basic');
    // Interval-preserving guard: Basic keeps ±12 semitones; Pro allows full C0..C8 (MIDI 12..108)!
    const canShiftAll = info.strings.every((s, idx) => {
      const nextSh = getStringSemitoneShift(info.presetKey, idx) + delta;
      const nextMidi = s.midi + nextSh;
      if (nextMidi < 12 || nextMidi > 108) return false;
      return isBasicMode ? (nextSh >= -12 && nextSh <= 12) : true;
    });
    if (!canShiftAll) {
      playClick();
      showToast(isBasicMode ? t('toastBasicRangeLimit') : t('toastFullRangeLimit'));
      return false;
    }

    if (withRulerGlide && state.pitchEditOpen) pedVisualOffset += delta;
    setPresetGlobalShift(info.presetKey, getPresetGlobalShift(info.presetKey) + delta);
    info.strings.forEach((_, idx) => {
      const cur = getStringSemitoneShift(info.presetKey, idx);
      setStringSemitoneShiftAbs(info.presetKey, idx, cur + delta);
    });
    recalcPitch();

    const sum = getAllStringShiftSummary(info);
    playClick(sum.val === 0);

    // Play crisp mini chord strum preview (up to 6 strings)
    if (state.inputSource === 'sim') {
      const a4 = getEffectiveA4();
      info.strings.slice(0, 6).forEach((s, i) => {
        const sh = getStringSemitoneShift(info.presetKey, i);
        setTimeout(() => playPluck(midiToFreq(s.midi + sh, a4, 0)), i * 28);
      });
    }
    renderHeadstockOrProStrings();
    if (withRulerGlide && state.pitchEditOpen) animatePedOffsetToZero(PED_GLIDE_MS);
    return true;
  }

  function positionPitchEditDock() {
    if (!state.pitchEditOpen || pitchDock.hidden) return;
    const anchor = state.appMode === 'pro'
      ? document.getElementById('proStringsPanel')
      : document.getElementById('headstockStage');
    if (!anchor) return;

    const vw = window.innerWidth;
    const vh = window.innerHeight;
    const ar = anchor.getBoundingClientRect();
    if (ar.width <= 0 || ar.height <= 0) return;

    const targetW = state.appMode === 'pro'
      ? Math.max(288, Math.min(468, Math.min(vw - 14, ar.width)))
      : Math.max(296, Math.min(440, Math.min(vw - 16, ar.width)));

    pitchDock.style.width = `${Math.round(targetW)}px`;

    let left = ar.left + (ar.width - targetW) * 0.5;
    left = Math.max(7, Math.min(vw - targetW - 7, left));
    pitchDock.style.left = `${Math.round(left)}px`;

    const dockH = pitchDock.offsetHeight || 176;
    const caret = document.getElementById('pedCaret');

    // In Pro mode, anchor ABOVE #proStringsPanel whenever space permits so string pills stay 100% uncovered!
    if (state.appMode === 'pro' && ar.top >= dockH + 14) {
      const aboveTop = Math.max(8, ar.top - dockH - 8);
      pitchDock.style.top = `${Math.round(aboveTop)}px`;
      caret.hidden = false;
      caret.className = 'ped-caret is-bottom';
      if (state.pedScope === 'all') {
        pitchDock.style.setProperty('--caret-x', `${Math.round(targetW * 0.5)}px`);
      } else {
        const selBtn = anchor.querySelector('.pro-str-box.is-selected');
        const selRect = selBtn ? selBtn.getBoundingClientRect() : ar;
        const cx = Math.max(22, Math.min(targetW - 22, (selRect.left + selRect.width * 0.5) - left));
        pitchDock.style.setProperty('--caret-x', `${Math.round(cx)}px`);
      }
      return;
    }

    const idealTop = ar.bottom + 8;
    const maxTop = Math.max(10, vh - dockH - 10);
    const finalTop = Math.min(idealTop, maxTop);
    pitchDock.style.top = `${Math.round(finalTop)}px`;

    if (Math.abs(finalTop - idealTop) <= 6) {
      caret.hidden = false;
      caret.className = 'ped-caret is-top';
      const anchorCenter = Math.max(24, Math.min(targetW - 24, (ar.left + ar.width * 0.5) - left));
      pitchDock.style.setProperty('--caret-x', `${Math.round(anchorCenter)}px`);
    } else {
      caret.hidden = true;
    }
  }

  // S-B Ruler Motion State: residual visual cell offset relative to committed state
  const PED_CELL_W = 46;
  const PED_GLIDE_MS = 135;
  let pedVisualOffset = 0;
  let pedAnimRaf = 0;
  let pedAnimFrom = 0;
  let pedAnimStartTs = 0;
  let pedHoverDelta = null;

  function resetPedRulerMotion() {
    if (pedAnimRaf) {
      cancelAnimationFrame(pedAnimRaf);
      pedAnimRaf = 0;
    }
    pedVisualOffset = 0;
    pedHoverDelta = null;
  }

  function animatePedOffsetToZero(durationMs = PED_GLIDE_MS) {
    if (pedAnimRaf) {
      cancelAnimationFrame(pedAnimRaf);
      pedAnimRaf = 0;
    }
    if (!state.pitchEditOpen || Math.abs(pedVisualOffset) < 0.002) {
      pedVisualOffset = 0;
      if (state.pitchEditOpen) renderPitchEditDock();
      return;
    }
    pedAnimFrom = pedVisualOffset;
    pedAnimStartTs = performance.now();
    const tick = (now) => {
      if (!state.pitchEditOpen) {
        pedVisualOffset = 0;
        pedAnimRaf = 0;
        return;
      }
      const t = Math.min(1, Math.max(0, (now - pedAnimStartTs) / durationMs));
      const eased = 1 - Math.pow(1 - t, 3); // easeOutCubic
      pedVisualOffset = pedAnimFrom * (1 - eased);
      renderPitchEditDock();
      if (t < 1) {
        pedAnimRaf = requestAnimationFrame(tick);
      } else {
        pedVisualOffset = 0;
        pedAnimRaf = 0;
        renderPitchEditDock();
      }
    };
    pedAnimRaf = requestAnimationFrame(tick);
  }

  function triggerPedGlideFromCommittedStep(committedStepDelta) {
    if (!state.pitchEditOpen || !committedStepDelta) return;
    pedVisualOffset += committedStepDelta;
    animatePedOffsetToZero(PED_GLIDE_MS);
  }

  function openPitchEditDock() {
    const info = getActivePresetInfo();
    if (!info.strings.length) return;
    playClick(true);
    resetPedRulerMotion();
    state.pitchEditSnapshot = JSON.parse(JSON.stringify(state.semitoneOffsets || {}));
    state.pitchEditGlobalSnapshot = JSON.parse(JSON.stringify(state.globalSemitoneShifts || {}));
    state.pitchEditFreeGlobalShift = 0;
    state.pitchEditStringsSnapshot = JSON.parse(JSON.stringify({
      liveCustomActive: state.liveCustomActive,
      liveCustomStrings: state.liveCustomStrings,
      liveLowExtCount: state.liveLowExtCount,
      liveHighExtCount: state.liveHighExtCount,
      liveRemovedLow: state.liveRemovedLow,
      liveRemovedHigh: state.liveRemovedHigh,
      selectedStrIdx: state.selectedStrIdx,
      autoString: state.autoString,
      tuneMode: state.tuneMode,
      resolvedMode: state.resolvedMode
    }));
    if (info.isFreeCustom) {
      const baseMap = {};
      info.strings.forEach(st => { baseMap[st.num] = st.midi; });
      state.pitchEditFreeBaseMap = baseMap;
    } else {
      state.pitchEditFreeBaseMap = null;
    }
    if (info.strings.length === 1) state.pedScope = 'single';
    if (state.pedScope !== 'all') {
      state.autoString = false;
      if (state.tuneMode !== 'MONO') {
        state.tuneMode = 'MONO';
        state.resolvedMode = 'MONO';
      }
    }
    state.pitchEditOpen = true;
    rootEl.dataset.pitchEdit = 'true';
    pitchDock.hidden = false;
    syncUI();
    requestAnimationFrame(() => {
      if (state.pitchEditOpen) renderPitchEditDock();
    });
  }

  function closePitchEditDock(revertToSnapshot = false) {
    resetPedRulerMotion();
    if (revertToSnapshot) {
      if (state.pitchEditStringsSnapshot) {
        Object.assign(state, JSON.parse(JSON.stringify(state.pitchEditStringsSnapshot)));
      }
      if (state.pitchEditSnapshot) {
        state.semitoneOffsets = JSON.parse(JSON.stringify(state.pitchEditSnapshot));
      }
      if (state.pitchEditGlobalSnapshot) {
        state.globalSemitoneShifts = JSON.parse(JSON.stringify(state.pitchEditGlobalSnapshot));
      }
      saveState();
      recalcPitch();
    }
    state.pitchEditSnapshot = null;
    state.pitchEditGlobalSnapshot = null;
    state.pitchEditStringsSnapshot = null;
    state.pitchEditFreeBaseMap = null;
    state.pitchEditFreeGlobalShift = 0;
    state.pitchEditOpen = false;
    rootEl.dataset.pitchEdit = 'false';
    pitchDock.hidden = true;
    syncUI();
  }

  function renderPitchEditDock() {
    if (!state.pitchEditOpen) return;
    const info = getActivePresetInfo();
    const count = info.strings.length;
    if (!count) {
      closePitchEditDock();
      return;
    }
    if (count <= 1) state.pedScope = 'single';

    const isAll = (state.pedScope === 'all' && count > 1);
    pitchDock.classList.toggle('is-all-scope', isAll);

    const idx = Math.max(0, Math.min(state.selectedStrIdx, count - 1));
    const s = info.strings[idx];
    const shift = info.isFreeCustom ? 0 : getStringSemitoneShift(info.presetKey, idx);
    const rulerBaseMidi = info.isFreeCustom ? getFreeEditBaseMidi(s) : s.midi;
    const rulerShift = info.isFreeCustom ? getFreeEditTempShift(s) : shift;
    const fp = formatNote(s.midi + shift);
    const gSum = getAllStringShiftSummary(info);

    const pedResetBtn = document.getElementById('btnPedResetAll');
    if (pedResetBtn) pedResetBtn.hidden = false;

    const scopeBar = document.getElementById('pedScopeBar');
    scopeBar.hidden = (count <= 1);
    const btnSingle = document.getElementById('btnPedScopeSingle');
    const btnAll = document.getElementById('btnPedScopeAll');
    btnSingle.textContent = t('pedScopeSingle', { num: s.num, note: `${fp.name}${fp.octave}` });
    btnAll.textContent = t('pedScopeAll', { count });
    btnSingle.className = 'ped-scope-btn' + (!isAll ? ' is-on-single' : '');
    btnAll.className = 'ped-scope-btn' + (isAll ? ' is-on-all' : '');

    const offTag = document.getElementById('pedOffsetTag');
    offTag.classList.toggle('is-all', isAll);

    if (isAll) {
      document.getElementById('pedStringTitle').innerHTML = t('pedTitleAllHtml', { count });
      offTag.textContent = gSum.label;
      offTag.style.color = '';
    } else {
      const strPref = escapeMarkup(t('pedStringPrefix', { num: s.num }));
      document.getElementById('pedStringTitle').innerHTML =
        `${strPref} · <strong>${escapeMarkup(fp.name)}<sub>${fp.octave}</sub></strong>`;
      if (rulerShift === 0) {
        offTag.textContent = info.isFreeCustom ? t('tagBase') : t('tagStd');
        offTag.style.color = 'var(--fg-sub)';
      } else {
        offTag.textContent = `${rulerShift > 0 ? '+' : ''}${rulerShift}`;
        offTag.style.color = rulerShift > 0 ? '#fb923c' : '#38bdf8';
      }
    }

    const downBtn = document.getElementById('btnPedSemitoneDown');
    const upBtn = document.getElementById('btnPedSemitoneUp');
    downBtn.className = 'ped-big-step ' + (isAll ? 'is-all-flat-btn' : 'is-flat-btn');
    upBtn.className = 'ped-big-step ' + (isAll ? 'is-all-sharp-btn' : 'is-sharp-btn');
    document.getElementById('lblPedSemiDown').innerHTML = isAll
      ? escapeMarkup(t('pedBtnAllDown'))
      : `&minus; ${escapeMarkup(t('btnSemiDown'))}`;
    document.getElementById('lblPedSemiUp').innerHTML = isAll
      ? escapeMarkup(t('pedBtnAllUp'))
      : `&#43; ${escapeMarkup(t('btnSemiUp'))}`;

    positionPitchEditDock();
    drawPitchRuler(rulerBaseMidi, rulerShift, isAll, gSum);
  }

  window.addEventListener('resize', () => {
    if (state.pitchEditOpen) renderPitchEditDock();
  });

  function getPedAllowedDeltaRange(info) {
    const count = info.strings.length;
    if (!count) return { minDelta: 0, maxDelta: 0 };
    const isAll = (state.pedScope === 'all' && count > 1);
    if (isAll) {
      if (info.isFreeCustom) {
        const midis = info.strings.map(st => st.midi);
        return { minDelta: 12 - Math.min(...midis), maxDelta: 108 - Math.max(...midis) };
      }
      const isBasicMode = (state.appMode === 'basic');
      let minD = -96, maxD = 96;
      info.strings.forEach((st, idx) => {
        const curSh = getStringSemitoneShift(info.presetKey, idx);
        const effM = st.midi + curSh;
        minD = Math.max(minD, 12 - effM);
        maxD = Math.min(maxD, 108 - effM);
        if (isBasicMode) {
          minD = Math.max(minD, -12 - curSh);
          maxD = Math.min(maxD, 12 - curSh);
        }
      });
      return { minDelta: minD, maxDelta: maxD };
    }
    const idx = Math.max(0, Math.min(state.selectedStrIdx, count - 1));
    const selS = info.strings[idx];
    if (info.isFreeCustom) {
      const curM = selS ? selS.midi : 57;
      return { minDelta: 12 - curM, maxDelta: 108 - curM };
    }
    const curSh = getStringSemitoneShift(info.presetKey, idx);
    const b = getSemitoneBoundsForString(info.presetKey, selS ? selS.midi : 60);
    return { minDelta: b.min - curSh, maxDelta: b.max - curSh };
  }

  function drawPitchRuler(baseMidi, currentShift, isAll = false, gSum = null) {
    const vp = document.getElementById('pedRulerViewport');
    const rect = vp.getBoundingClientRect();
    if (rect.width <= 0) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const W = Math.floor(rect.width);
    const H = Math.floor(rect.height);
    if (rulerCanvas.width !== W * dpr || rulerCanvas.height !== H * dpr) {
      rulerCanvas.width = W * dpr;
      rulerCanvas.height = H * dpr;
      rulerCtx.setTransform(dpr, 0, 0, dpr, 0, 0);
    }
    rulerCtx.clearRect(0, 0, W, H);

    const cellW = PED_CELL_W;
    const cx = W * 0.5;
    const isLight = (rootEl.dataset.background === 'light' || rootEl.dataset.background === 'mid-light');
    const curInfo = getActivePresetInfo();
    const isFreeMode = Boolean(curInfo.isFreeCustom);

    if (isAll && gSum) {
      const curVal = gSum.val;
      const allowedAll = getPedAllowedDeltaRange(curInfo);
      const minAll = curVal + allowedAll.minDelta;
      const maxAll = curVal + allowedAll.maxDelta;
      for (let sh = minAll; sh <= maxAll; sh++) {
        const relCells = (sh - curVal) + pedVisualOffset;
        const x = cx + relCells * cellW;
        if (x < -cellW || x > W + cellW) continue;
        const isCur = (sh === curVal);
        const isZero = (!isFreeMode && sh === 0);
        const isFreeOrigin = (isFreeMode && sh === 0 && !isCur);
        const isHover = (!rulerDrag && pedHoverDelta !== null && (sh - curVal) === pedHoverDelta && !isCur);

        if (isCur) {
          rulerCtx.fillStyle = sh === 0 ? 'rgba(167, 139, 250, 0.20)' : (sh > 0 ? 'rgba(251, 191, 36, 0.24)' : 'rgba(167, 139, 250, 0.28)');
          rulerCtx.beginPath();
          rulerCtx.roundRect(x - cellW * 0.44, 3, cellW * 0.88, H - 6, 7);
          rulerCtx.fill();
        } else if (isHover) {
          rulerCtx.fillStyle = isLight ? 'rgba(15, 23, 42, 0.06)' : 'rgba(255, 255, 255, 0.07)';
          rulerCtx.strokeStyle = 'rgba(167, 139, 250, 0.45)';
          rulerCtx.lineWidth = 1;
          rulerCtx.beginPath();
          rulerCtx.roundRect(x - cellW * 0.44, 4, cellW * 0.88, H - 8, 7);
          rulerCtx.fill();
          rulerCtx.stroke();
        }

        const topTxt = sh === 0 ? (isFreeMode ? '0' : 'STD') : (sh > 0 ? `+${sh}` : `${sh}`);
        const subTxt = sh === 0
          ? (isFreeMode ? t('tagBase') : t('tagStdRulerSub'))
          : sh === -1 ? 'Half♭' : sh === -2 ? 'Whole♭' : sh > 0 ? `Capo${sh}` : `${Math.abs(sh)}♭`;

        rulerCtx.fillStyle = isCur
          ? (isLight ? '#0f172a' : '#ffffff')
          : (isZero
            ? '#22c55e'
            : (isFreeOrigin
              ? (isLight ? '#6366f1' : '#c4b5fd')
              : (isHover ? (isLight ? '#1e293b' : '#e2e8f0') : (isLight ? '#475569' : '#94a3b8'))));
        rulerCtx.font = `${isCur ? 900 : 750} ${isCur ? 13 : 11}px ui-monospace, monospace`;
        rulerCtx.textAlign = 'center';
        rulerCtx.textBaseline = 'middle';
        rulerCtx.fillText(topTxt, x, H * 0.41);

        rulerCtx.fillStyle = isZero
          ? '#22c55e'
          : (isFreeOrigin ? (isLight ? 'rgba(99,102,241,0.8)' : 'rgba(196,181,253,0.78)') : 'rgba(148,163,184,0.62)');
        rulerCtx.font = '700 8px system-ui, sans-serif';
        rulerCtx.fillText(subTxt, x, H * 0.78);
      }
      return;
    }

    const singleBounds = getSemitoneBoundsForString(curInfo.presetKey, baseMidi);
    for (let sh = singleBounds.min; sh <= singleBounds.max; sh++) {
      const relCells = (sh - currentShift) + pedVisualOffset;
      const x = cx + relCells * cellW;
      if (x < -cellW || x > W + cellW) continue;
      const midiVal = baseMidi + sh;
      const note = formatNote(midiVal);
      const isCur = (sh === currentShift);
      const isZero = (!isFreeMode && sh === 0);
      const isFreeOrigin = (isFreeMode && sh === 0 && !isCur);
      const isHover = (!rulerDrag && pedHoverDelta !== null && (sh - currentShift) === pedHoverDelta && !isCur);

      if (isCur) {
        rulerCtx.fillStyle = sh === 0
          ? 'rgba(56, 189, 248, 0.18)'
          : (sh > 0 ? 'rgba(251, 146, 60, 0.24)' : 'rgba(56, 189, 248, 0.24)');
        rulerCtx.beginPath();
        rulerCtx.roundRect(x - cellW * 0.44, 3, cellW * 0.88, H - 6, 7);
        rulerCtx.fill();
      } else if (isHover) {
        rulerCtx.fillStyle = isLight ? 'rgba(15, 23, 42, 0.06)' : 'rgba(255, 255, 255, 0.07)';
        rulerCtx.strokeStyle = 'rgba(56, 189, 248, 0.45)';
        rulerCtx.lineWidth = 1;
        rulerCtx.beginPath();
        rulerCtx.roundRect(x - cellW * 0.44, 4, cellW * 0.88, H - 8, 7);
        rulerCtx.fill();
        rulerCtx.stroke();
      }

      rulerCtx.fillStyle = isCur
        ? (isLight ? '#0f172a' : '#ffffff')
        : (isZero
          ? '#22c55e'
          : (isFreeOrigin
            ? (isLight ? '#6366f1' : '#c4b5fd')
            : (isHover ? (isLight ? '#1e293b' : '#e2e8f0') : (isLight ? '#475569' : '#94a3b8'))));
      rulerCtx.font = `${isCur ? 900 : 750} ${isCur ? 13 : 11}px system-ui, sans-serif`;
      rulerCtx.textAlign = 'center';
      rulerCtx.textBaseline = 'middle';
      rulerCtx.fillText(`${note.name}${note.octave}`, x, H * 0.43, cellW * 0.84);

      rulerCtx.fillStyle = isZero
        ? '#22c55e'
        : (isFreeOrigin ? (isLight ? 'rgba(99,102,241,0.8)' : 'rgba(196,181,253,0.78)') : 'rgba(148,163,184,0.55)');
      rulerCtx.font = '700 8.5px ui-monospace, monospace';
      const subLabel = sh === 0
        ? (isFreeMode ? t('tagBase') : 'STD')
        : (sh > 0 ? `+${sh}` : `${sh}`);
      rulerCtx.fillText(subLabel, x, H * 0.79);
    }
  }

  // Commit an arbitrary multi-semitone step cleanly across Single / Free-Single / All-Strings
  function commitPedSemitoneDelta(delta, withGlide = false) {
    const info = getActivePresetInfo();
    if (!info.strings.length) return 0;
    const allowed = getPedAllowedDeltaRange(info);
    const clampedDelta = Math.max(allowed.minDelta, Math.min(allowed.maxDelta, Math.round(delta)));
    if (clampedDelta === 0) return 0;

    const isAll = (state.pedScope === 'all' && info.strings.length > 1);
    if (isAll) {
      const ok = stepAllStringsSemitone(clampedDelta, false);
      if (ok && withGlide) triggerPedGlideFromCommittedStep(clampedDelta);
      return ok ? clampedDelta : 0;
    }

    const idx = Math.max(0, Math.min(state.selectedStrIdx, info.strings.length - 1));
    const selS = info.strings[idx];
    if (info.isFreeCustom && selS) {
      ensureFreeCustomMutableStrings();
      const targetObj = state.liveCustomStrings.find(x => x.num === selS.num);
      if (!targetObj) return 0;
      targetObj.midi = Math.max(12, Math.min(108, targetObj.midi + clampedDelta));
      syncGlobalShiftIfUniform(getActivePresetInfo());
      if (withGlide) pedVisualOffset += clampedDelta;
      recalcPitch();
      playClick(state.pitchEditOpen && getFreeEditTempShift(targetObj) === 0);
      if (!state.tunerMuted) playPluck(state.targetFreq);
      renderHeadstockOrProStrings();
      if (withGlide) animatePedOffsetToZero(PED_GLIDE_MS);
      return clampedDelta;
    }

    const curSh = getStringSemitoneShift(info.presetKey, idx);
    const nextSh = curSh + clampedDelta;
    if (withGlide) pedVisualOffset += clampedDelta;
    setStringSemitoneShiftAbs(info.presetKey, idx, nextSh, selS ? selS.midi : null);
    syncGlobalShiftIfUniform(getActivePresetInfo());
    recalcPitch();
    playClick(nextSh === 0);
    if (!state.tunerMuted) playPluck(state.targetFreq);
    renderHeadstockOrProStrings();
    if (withGlide) animatePedOffsetToZero(PED_GLIDE_MS);
    return clampedDelta;
  }

  // S-B Ruler Input: 1:1 Continuous Drag Follow + Magnetic Release Glide + Visible-Note Tap!
  let rulerDrag = null;
  const rulerVp = document.getElementById('pedRulerViewport');
  rulerVp.addEventListener('pointerdown', (e) => {
    if (!e.isPrimary || e.button !== 0 || rulerDrag || !state.pitchEditOpen) return;
    const info = getActivePresetInfo();
    if (!info.strings.length) return;
    if (pedAnimRaf) {
      cancelAnimationFrame(pedAnimRaf);
      pedAnimRaf = 0;
    }
    pedHoverDelta = null;
    rulerVp.setPointerCapture(e.pointerId);
    rulerDrag = {
      pointerId: e.pointerId,
      startX: e.clientX,
      startY: e.clientY,
      maxMove: 0,
      didDrag: false,
      lastX: e.clientX,
      startOffset: pedVisualOffset
    };
  });

  rulerVp.addEventListener('pointermove', (e) => {
    if (!state.pitchEditOpen || !e.isPrimary || (rulerDrag && rulerDrag.pointerId !== e.pointerId)) return;
    const info = getActivePresetInfo();
    if (!info.strings.length) return;

    if (!rulerDrag) {
      const rect = rulerVp.getBoundingClientRect();
      const localX = e.clientX - rect.left;
      const rawCell = Math.round((localX - rect.width * 0.5) / PED_CELL_W - pedVisualOffset);
      const allowed = getPedAllowedDeltaRange(info);
      const nextHover = (rawCell >= allowed.minDelta && rawCell <= allowed.maxDelta) ? rawCell : null;
      if (nextHover !== pedHoverDelta) {
        pedHoverDelta = nextHover;
        renderPitchEditDock();
      }
      return;
    }

    const totalDx = e.clientX - rulerDrag.startX;
    const totalDy = e.clientY - rulerDrag.startY;
    rulerDrag.maxMove = Math.max(rulerDrag.maxMove, Math.hypot(totalDx, totalDy));
    if (rulerDrag.maxMove >= 5) {
      rulerDrag.didDrag = true;
      rulerVp.classList.add('is-dragging');
    }
    if (!rulerDrag.didDrag) return;

    const frameDx = e.clientX - rulerDrag.lastX;
    rulerDrag.lastX = e.clientX;
    let nextOffset = pedVisualOffset + (frameDx / PED_CELL_W);

    // Commit semitone steps whenever crossing +/- 0.5 cell boundary
    while (nextOffset <= -0.5) {
      const allowed = getPedAllowedDeltaRange(getActivePresetInfo());
      if (allowed.maxDelta >= 1) {
        const stepped = commitPedSemitoneDelta(1, false);
        if (!stepped) break;
        nextOffset += stepped;
      } else {
        break;
      }
    }
    while (nextOffset >= 0.5) {
      const allowed = getPedAllowedDeltaRange(getActivePresetInfo());
      if (allowed.minDelta <= -1) {
        const stepped = commitPedSemitoneDelta(-1, false);
        if (!stepped) break;
        nextOffset += stepped;
      } else {
        break;
      }
    }

    // Apply subtle rubber-band damping past valid pitch limits
    const finalAllowed = getPedAllowedDeltaRange(getActivePresetInfo());
    if (nextOffset < 0 && finalAllowed.maxDelta <= 0) {
      nextOffset *= 0.24;
    } else if (nextOffset > 0 && finalAllowed.minDelta >= 0) {
      nextOffset *= 0.24;
    }
    pedVisualOffset = Math.max(-0.62, Math.min(0.62, nextOffset));
    renderPitchEditDock();
  });

  function finishRulerPointer(e) {
    if (!rulerDrag || rulerDrag.pointerId !== e.pointerId) return;
    const d = rulerDrag;
    rulerDrag = null;
    rulerVp.classList.remove('is-dragging');

    if (!state.pitchEditOpen) return;
    if (e.type === 'pointerup' && !d.didDrag && d.maxMove < 5) {
      // Clean Tap on a Visible Note Cell!
      const info = getActivePresetInfo();
      if (!info.strings.length) return;
      const rect = rulerVp.getBoundingClientRect();
      const clickX = e.clientX - rect.left;
      const clickedCellDelta = Math.round((clickX - rect.width * 0.5) / PED_CELL_W - d.startOffset);
      const allowed = getPedAllowedDeltaRange(info);
      if (clickedCellDelta === 0) {
        playClick(false);
        if (!state.tunerMuted) playPluck(state.targetFreq);
        animatePedOffsetToZero(PED_GLIDE_MS);
        return;
      }
      if (clickedCellDelta >= allowed.minDelta && clickedCellDelta <= allowed.maxDelta) {
        commitPedSemitoneDelta(clickedCellDelta, true);
      } else {
        animatePedOffsetToZero(PED_GLIDE_MS);
      }
      return;
    }

    // Release after S-B 1:1 Analog Drag -> Smooth 135ms Magnetic Settle into Center!
    animatePedOffsetToZero(PED_GLIDE_MS);
  }

  rulerVp.addEventListener('pointerup', finishRulerPointer);
  rulerVp.addEventListener('pointercancel', finishRulerPointer);
  rulerVp.addEventListener('lostpointercapture', finishRulerPointer);
  rulerVp.addEventListener('pointerleave', () => {
    if (!rulerDrag && pedHoverDelta !== null) {
      pedHoverDelta = null;
      if (state.pitchEditOpen) renderPitchEditDock();
    }
  });

  // ======================================================================
  // 10. 14-Segment Alphabet LCD + Fixed Ghost ♯/♭ + 2/4-Stage Strobe Canvas
  // ======================================================================
  const canvas = document.getElementById('tunerCanvas');
  const ctx = drawingContext(canvas);
  let lastTs = performance.now();

  // Candidate A Palette: 1f·2f·4f unified octave luminance steps + lone 3f (5th partial) contrasting tone
  const THEMES = {
    cyan:       { pri: '#38bdf8', sec: '#06b6d4', b3: '#fbbf24', b4: '#0284c7', lock: '#22c55e', flat: '#38bdf8', sharp: '#fb7185', warn: '#fbbf24' },
    emerald:    { pri: '#34d399', sec: '#10b981', b3: '#fbbf24', b4: '#059669', lock: '#22c55e', flat: '#38bdf8', sharp: '#fb7185', warn: '#facc15' },
    violet:     { pri: '#c084fc', sec: '#a855f7', b3: '#fbbf24', b4: '#7c3aed', lock: '#22c55e', flat: '#60a5fa', sharp: '#fb7185', warn: '#fbbf24' },
    lightcolor: { pri: '#0284c7', sec: '#0891b2', b3: '#ea580c', b4: '#0369a1', lock: '#16a34a', flat: '#0284c7', sharp: '#e11d48', warn: '#d97706' },
    paper:      { pri: '#0f172a', sec: '#1e293b', b3: '#78716c', b4: '#334155', lock: '#059669', flat: '#0284c7', sharp: '#e11d48', warn: '#d97706' }
  };

  function mountCanvasIntoActiveHost() {
    const targetHost = state.appMode === 'pro'
      ? document.getElementById('proCanvasHost')
      : document.getElementById('basicCanvasHost');
    if (canvas.parentElement !== targetHost) {
      targetHost.insertBefore(canvas, targetHost.firstChild);
      updateCanvasBackingFromHost(targetHost);
    }
  }

  // Source-image landmarks (relative to the trace crop) and contact points on each headstock.
  const clipDrawings = {
    split:  { pad: [88, 170], shoe: [88, 10], jack: [14, 126] },
    inline: { pad: [116, 285], shoe: [103, 181], jack: [43, 260] }
  };
  const clipSeats = {
    gtr_3x3: { drawing: 'split', x: 120, y: 23, scale: 0.52 },
    uke_2x2: { drawing: 'split', x: 120, y: 26, scale: 0.50 },
    gtr_6l:  { drawing: 'inline', x: 173, y: 23, scale: 0.66 },
    bass_4l: { drawing: 'inline', x: 171, y: 23, scale: 0.65 }
  };

  function installClip(svg, type) {
    const seat = clipSeats[type];
    const { pad } = clipDrawings[seat.drawing];
    const drawing = document.getElementById('clipParts').content.querySelector('[data-trace="' + seat.drawing + '"]');
    const transform = `translate(${seat.x} ${seat.y}) scale(${seat.scale}) translate(${-pad[0]} ${-pad[1]})`;
    const back = drawing.querySelector('[data-piece="back"]').cloneNode(true);
    const front = drawing.querySelector('[data-piece="front"]').cloneNode(true);
    for (const piece of [back, front]) {
      piece.setAttribute('transform', transform);
      piece.classList.add('clip-part');
    }
    front.dataset.drawing = seat.drawing;
    svg.prepend(back);
    svg.append(front);
  }

  function positionClip(workspace, assembly, landscape) {
    const front = assembly.querySelector('[data-piece="front"]');
    if (!front) return;
    const matrix = front.getScreenCTM();
    if (!matrix) return;
    const drawing = clipDrawings[front.dataset.drawing];
    const zone = workspace.querySelector('.basic-screen-zone');
    const housing = zone.querySelector('.basic-display-housing');

    if (!landscape) {
      // The display ends exactly at the swivel flange, including after rotation or a preset change.
      const shoe = new DOMPoint(...drawing.shoe).matrixTransform(matrix);
      const room = shoe.y - zone.getBoundingClientRect().top;
      const height = Math.min(room, Math.max(168, Math.min(258, zone.clientWidth * 0.76)));
      housing.style.setProperty('--display-height', Math.max(1, height) + 'px');
      housing.style.setProperty('--display-top', Math.max(0, room - height) + 'px');
      return;
    }

    const box = workspace.getBoundingClientRect();
    const unit = housing.getBoundingClientRect();
    const socket = new DOMPoint(...drawing.jack).matrixTransform(matrix);
    // Start at the top of the case and pass above the highest string label.
    const x1 = unit.right - housing.clientWidth * 0.14 - housing.clientLeft - 5 - box.left;
    const y1 = unit.top - 8 - box.top;
    const x2 = socket.x - box.left;
    const y2 = socket.y - box.top;
    const span = x2 - x1;
    const topLabel = Math.min(...Array.from(assembly.querySelectorAll('.str-box'),
      label => label.getBoundingClientRect().top - box.top));
    const guideY = Math.min(topLabel - 14, y2 + 12, y1 + 10);
    const midX = x1 + span * 0.42;
    const lift = Math.min(38, Math.max(6, y1 - 3));
    const d = `M ${x1} ${y1}
      C ${x1} ${y1 - lift}, ${x1 + span * 0.18} ${guideY}, ${midX} ${guideY}
      S ${x2 - span * 0.19} ${y2 - 7}, ${x2} ${y2}`;
    document.getElementById('clipCableCurve').setAttribute('d', d);
  }

  function syncBasicResponsiveScale() {
    const ws = document.getElementById('basicWorkspace');
    const stage = document.getElementById('headstockStage');
    if (!ws || state.appMode !== 'basic') return;

    const vw = window.innerWidth || 360;
    const vh = window.innerHeight || 700;

    // 1. Scale bottom corner controls & step up icon base size on roomy screens
    const roomyScreen = (vw >= 500 && vh >= 660);
    const instBasePx = roomyScreen ? 52 : 46;
    const gearBasePx = roomyScreen ? 44 : 40;
    ws.style.setProperty('--inst-icon-px', `${instBasePx}px`);
    ws.style.setProperty('--gear-icon-px', `${gearBasePx}px`);

    let dockScale = Math.max(0.68, Math.min(1.0, Math.min(vw / 350, vh / 640)));

    const applyLodAndDock = (finalDockScale) => {
      ws.style.setProperty('--dock-scale', finalDockScale.toFixed(3));
      const useHd = (instBasePx * finalDockScale) >= 38;
      const sig = `${state.basicPresetId}:${useHd ? 'hd' : 'compact'}`;
      if (ws.dataset.lodSig !== sig) {
        ws.dataset.lodSig = sig;
        const instSlot = document.getElementById('basicPresetIcon');
        const gearBtn = document.getElementById('btnBasicGear');
        if (instSlot) instSlot.innerHTML = getBasicInstStencilSVG(state.basicPresetId, useHd);
        if (gearBtn) gearBtn.innerHTML = getBasicGearVectorSVG(useHd);
      }
    };

    const info = getActivePresetInfo();
    if (!stage || info.headstock === 'none' || info.strings.length === 0) {
      applyLodAndDock(dockScale);
      return;
    }

    const assembly = stage.querySelector('.headstock-assembly');
    if (!assembly) {
      applyLodAndDock(dockScale);
      return;
    }

    const stageW = stage.clientWidth || vw - 28;
    const stageH = stage.clientHeight || vh * 0.45;
    const mounted = ws.classList.contains('mounted');
    const basicAspect = vw / Math.max(1, vh);
    const isWideRow = (vw >= 500 && vh <= 520 && basicAspect >= 1.32) || (vw >= 760 && basicAspect >= 1.18);
    const pillSideW = (state.basicNaming === 'solfege' ? 14 : 0) + (state.basicShowOctave ? 62 : 52);

    // Canonical 1.0x reference dimensions per headstock type
    let baseH = 360;
    let reqW = 316;
    let reqH = 368;

    if (info.headstock === 'gtr_3x3') {
      baseH = 360; // svgW = 194.6
      reqW = 194.6 + (pillSideW + 6) * 2 + 8;
      reqH = 368;
    } else if (info.headstock === 'uke_2x2') {
      baseH = 304; // svgW = 197.7
      reqW = 197.7 + (pillSideW + 6) * 2 + 8;
      reqH = 314;
    } else if (info.headstock === 'bass_4l') {
      baseH = 336; // svgW = 181.6, shifted left so left half needs 0.608*181.6 + pillSideW
      reqW = (110.5 + pillSideW + 8) * 2;
      reqH = 344;
    } else {
      // gtr_6l: svgH = 364, svgW = 195.0, left half needs 97.5 + pillSideW
      baseH = 364;
      reqW = (97.5 + pillSideW + 6) * 2;
      reqH = 372;
    }

    const scaleW = stageW / reqW;
    const scaleH = mounted && isWideRow ? stageH / (reqH + 60) : stageH / reqH;
    const hsScale = Math.max(0.36, Math.min(scaleW, scaleH, 1.05));

    assembly.style.setProperty('--hs-base-h', `${baseH}px`);
    assembly.style.setProperty('--hs-scale', hsScale.toFixed(4));

    const cornerTotalBaseH = instBasePx + gearBasePx + 34;
    // Ensure bottom-right corner dock never collides vertically with right-side pills (3L3R / Ukulele) in narrow portrait windows
    if (!isWideRow && (info.headstock === 'gtr_3x3' || info.headstock === 'uke_2x2')) {
      const rightPillBottomFromFloor = (info.headstock === 'gtr_3x3' ? 161 : 143) * hsScale;
      const maxDockForClearance = (rightPillBottomFromFloor - 10) / cornerTotalBaseH;
      if (maxDockForClearance < dockScale) {
        dockScale = Math.max(0.58, maxDockForClearance);
      }
    }
    // Ensure bottom-left stepper never collides vertically with lowest left pill in 6-inline / Bass
    if (!isWideRow && (info.headstock === 'gtr_6l' || info.headstock === 'bass_4l')) {
      const leftPillBottomFromFloor = (info.headstock === 'gtr_6l' ? 117 : 105) * hsScale;
      const stepperBaseH = (vh <= 600) ? 46 : 74;
      const maxDockLeft = (leftPillBottomFromFloor - 6) / stepperBaseH;
      if (maxDockLeft < dockScale) {
        dockScale = Math.max(0.58, maxDockLeft);
      }
    }

    applyLodAndDock(dockScale);
    if (mounted) positionClip(ws, assembly, isWideRow);
  }

  function syncProElasticLayout() {
    const rigEl = document.querySelector('.pro-rig-shell');
    const stageEl = document.querySelector('.pro-pedal-stage');
    const stompBayEl = document.getElementById('proStompBay');
    if (!rigEl) return;

    const vw = window.innerWidth || 390;
    const vh = window.innerHeight || 800;
    const proAspect = vw / Math.max(1, vh);
    const compactWide = vw >= 520 && vw < 700 && vh <= 450 && proAspect >= 1.35;
    const shouldWide = compactWide || (vw >= 700 && vh <= 530 && proAspect >= 1.28) || (vw >= 760 && proAspect >= 1.18);
    rootEl.dataset.proWide = shouldWide ? 'true' : 'false';

    const info = state.appMode === 'pro' ? getActivePresetInfo() : { strings: [], layout: 'standard' };
    const strCnt = info.strings ? info.strings.length : 0;
    const stompAllowed = Boolean(state.showStompBay) && strCnt <= 14 && ((shouldWide && !compactWide) || vh >= 570);
    if (stompBayEl) {
      stompBayEl.hidden = !stompAllowed;
    }

    if (shouldWide) {
      const wideMaxH = strCnt > 20 ? 554 : (stompAllowed ? 484 : 422);
      rigEl.style.setProperty('--pro-pedal-max-h', `min(${wideMaxH}px, 100%)`);
      rigEl.style.setProperty('--pro-scr-h', '100%');
      rigEl.style.setProperty('--pro-row-h', compactWide ? '34px' : '42px');
      rigEl.style.setProperty('--pro-mini-h', compactWide ? '30px' : '34px');
      rigEl.style.setProperty('--pro-sbox-h', compactWide ? '32px' : '38px');
      rigEl.style.setProperty('--pro-deck-gap', compactWide ? '6px' : '9px');
      rigEl.style.setProperty('--pro-panel-pad-v', compactWide ? '7px' : '9px');
      rigEl.style.setProperty('--pro-stomp-h', '66px');
      return;
    }

    const stageH = (stageEl && stageEl.clientHeight > 120) ? (stageEl.clientHeight - 6) : (vh - 16);
    const userMaxH = state.proPedalMaxH >= 920 ? stageH : state.proPedalMaxH;
    const innerW = Math.max(264, Math.min(462, (rigEl.clientWidth || Math.min(vw - 16, 486)) - 24));

    // Estimate minimum deck floor so multi-row strings (up to 47-string harp) NEVER clip
    let cols = 6;
    if (strCnt <= 7) cols = Math.max(1, strCnt);
    else if (strCnt === 8) cols = 4;
    else if (strCnt <= 10) cols = 5;
    else if (strCnt <= 12) cols = 6;
    else cols = 7;

    const isKalSym = (info.layout === 'kalimba_sym' && strCnt >= 6);
    let strRows = 1;
    if (strCnt === 0) {
      strRows = state.showChromaticBar ? (vw <= 480 ? 2 : 1) : 1;
    } else if (isKalSym) {
      strRows = 2;
    } else {
      strRows = Math.max(1, Math.ceil(strCnt / cols));
    }
    const rowUnitH = strCnt === 0
      ? (state.showChromaticBar ? 35 : 30)
      : (strCnt > 21 ? 23.5 : (strCnt > 10 ? 28.5 : 44));
    const baseStringsH = 50 + strRows * rowUnitH;
    const minDeckFloor = Math.round(38 * 3 + 6.5 * 4 + baseStringsH + (stompAllowed ? 68 : 0));

    const silkAndChassisPad = 68;
    const lowHzShown = state.resolvedMode !== 'POLY' && state.showLowHzWarn && state.inputProfile === 'mic' && state.targetFreq < 55.0;
    const minSafeScr = lowHzShown ? 162 : 148;
    const rawTargetH = Math.max(460, Math.min(stageH, userMaxH));
    const maxPossibleScr = Math.max(minSafeScr, rawTargetH - silkAndChassisPad - minDeckFloor);
    const desiredScr = state.proScreenRatio >= 1.45
      ? maxPossibleScr
      : Math.round(innerW * state.proScreenRatio);
    const scrH = Math.max(minSafeScr, Math.min(maxPossibleScr, desiredScr));

    // Prevent hollow gaps when stomp bay is off or screen ratio is small by capping comfortable deck growth
    const maxComfortDeck = minDeckFloor + (stompAllowed ? 118 : 94);
    const effectivePedalCap = state.proScreenRatio >= 1.45
      ? userMaxH
      : Math.min(userMaxH, silkAndChassisPad + scrH + maxComfortDeck);
    rigEl.style.setProperty('--pro-pedal-max-h', `${Math.round(effectivePedalCap)}px`);

    const finalPedalH = Math.max(440, Math.min(stageH, effectivePedalCap));
    const deckBudget = Math.max(minDeckFloor, finalPedalH - silkAndChassisPad - scrH);

    // P-1 Elastic Deck Growth: leftover pedal budget expands deck rows, pills, and pads moderately!
    const extraPx = Math.max(0, deckBudget - minDeckFloor);
    const t = Math.max(0, Math.min(1, extraPx / 116));

    const rowH = Math.round(38 + t * 9);        // 38px -> 47px
    const miniH = Math.round(32 + t * 5);       // 32px -> 37px
    const sboxH = Math.round(33 + t * 9);       // 33px -> 42px
    const deckGap = (6.0 + t * 4.5).toFixed(1); // 6.0px -> 10.5px
    const padV = Math.round(6.5 + t * 4.5);     // 7px -> 11px
    const stompH = Math.round(58 + t * 14);     // 58px -> 72px (never over-stretches!)

    rigEl.style.setProperty('--pro-scr-h', `${scrH}px`);
    rigEl.style.setProperty('--pro-row-h', `${rowH}px`);
    rigEl.style.setProperty('--pro-mini-h', `${miniH}px`);
    rigEl.style.setProperty('--pro-sbox-h', `${sboxH}px`);
    rigEl.style.setProperty('--pro-deck-gap', `${deckGap}px`);
    rigEl.style.setProperty('--pro-panel-pad-v', `${padV}px`);
    rigEl.style.setProperty('--pro-stomp-h', `${stompH}px`);
  }

  try {
    if (typeof ResizeObserver !== 'undefined') {
      const basicRo = new ResizeObserver(() => {
        if (state.appMode === 'basic') syncBasicResponsiveScale();
      });
      const wsTarget = document.getElementById('basicWorkspace');
      const hsTarget = document.getElementById('headstockStage');
      if (wsTarget) basicRo.observe(wsTarget);
      if (hsTarget) basicRo.observe(hsTarget);
    }
  } catch (e) {}
  window.addEventListener('resize', () => {
    if (state.appMode === 'basic') syncBasicResponsiveScale();
  });

  let cachedCanvasW = 340;
  let cachedCanvasH = 220;
  let canvasDirty = true;
  let lastNativePollTs = -100;

  function updateCanvasBackingFromHost(hostEl) {
    if (!hostEl) return;
    const rect = hostEl.getBoundingClientRect();
    if (rect.width < 20 || rect.height < 20) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const W = Math.max(150, Math.floor(rect.width));
    const H = Math.max(92, Math.floor(rect.height));
    cachedCanvasW = W;
    cachedCanvasH = H;
    if (canvas.width !== Math.floor(W * dpr) || canvas.height !== Math.floor(H * dpr)) {
      canvas.width = Math.floor(W * dpr);
      canvas.height = Math.floor(H * dpr);
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    }
    canvasDirty = true;
  }

  try {
    if (typeof ResizeObserver !== 'undefined') {
      const canvasHostRo = new ResizeObserver(entries => {
        for (const entry of entries) {
          if (canvas.parentElement === entry.target) {
            const dpr = Math.min(window.devicePixelRatio || 1, 2);
            const W = Math.max(150, Math.floor(entry.contentRect.width));
            const H = Math.max(92, Math.floor(entry.contentRect.height));
            cachedCanvasW = W;
            cachedCanvasH = H;
            if (canvas.width !== Math.floor(W * dpr) || canvas.height !== Math.floor(H * dpr)) {
              canvas.width = Math.floor(W * dpr);
              canvas.height = Math.floor(H * dpr);
              ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
            }
            canvasDirty = true;
          }
        }
      });
      const bHost = document.getElementById('basicCanvasHost');
      const pHost = document.getElementById('proCanvasHost');
      if (bHost) canvasHostRo.observe(bHost);
      if (pHost) canvasHostRo.observe(pHost);
    }
  } catch (e) {}

  function syncCanvasSize() {
    return { W: cachedCanvasW, H: cachedCanvasH };
  }

  // Authentic Hardware Tuner 10-Segment Stencil (Candidate C: 7.5° Slant + Arched Caps + Left-Offset 3-Part Spine)
  // Segments: [0:top, 1:topL, 2:topR, 3:botL, 4:botR, 5:bot, 6:innerTop, 7:innerMidCross, 8:innerBot, 9:midRight]
  const TUNER_LCD_SEG_MAP = {
    'A': [1, 1, 1, 1, 1, 0,  0, 1, 0, 1],
    'B': [1, 0, 1, 0, 1, 1,  1, 1, 1, 1], // Serif capital B (left-offset spine + upper/lower loops)
    'C': [1, 1, 0, 1, 0, 1,  0, 0, 0, 0],
    'D': [1, 0, 1, 0, 1, 1,  1, 1, 1, 0], // Serif capital D (left-offset spine + wide open bowl)
    'E': [1, 1, 0, 1, 0, 1,  0, 1, 0, 1],
    'F': [1, 1, 0, 1, 0, 0,  0, 1, 0, 1],
    'G': [1, 1, 0, 1, 1, 1,  0, 0, 0, 1], // Right-half inward hook only (never looks like 6)
    'H': [0, 1, 1, 1, 1, 0,  0, 1, 0, 1]
  };

  function fillSlantedPoly(c, pts, slantTan, cy) {
    c.beginPath();
    for (let i = 0; i < pts.length; i++) {
      const px = pts[i][0] + (cy - pts[i][1]) * slantTan;
      const py = pts[i][1];
      if (i === 0) c.moveTo(px, py);
      else c.lineTo(px, py);
    }
    c.closePath();
    c.fill();
  }

  function drawRetroLcd14SegNote(c, cx, cy, h, noteStr, onColor, ghostColor) {
    const letter = noteStr.charAt(0).toUpperCase();
    const isSharp = noteStr.includes('♯') || noteStr.includes('#');
    const isFlat = noteStr.includes('♭') || noteStr.includes('b');

    const w = h * 0.60;
    const t = h * 0.118;
    const g = Math.max(0.95, h * 0.022);
    const slantTan = Math.tan((7.5 * Math.PI) / 180);

    const x0 = cx - w * 0.50;
    const x1 = x0 + w;
    const y0 = cy - h * 0.5;
    const y1 = y0 + h;
    const ym = cy;

    const ix0 = x0 + t + g * 1.12;
    const ix1 = ix0 + t * 0.96;

    const cTop = y0 + t * 0.44;
    const cBot = y1 - t * 0.44;
    const innerTopY = y0 + t * 1.24;
    const innerBotY = y1 - t * 1.24;
    const midHalf = t * 0.48;
    const rxStart = ix1 + g * 0.95;
    const rxEnd = x1 - t - g * 0.95;

    const mask = TUNER_LCD_SEG_MAP[letter] || TUNER_LCD_SEG_MAP['E'];
    const sx = (x, y) => x + (cy - y) * slantTan;

    const paintTopArch = (col) => {
      c.fillStyle = col;
      c.beginPath();
      c.moveTo(sx(x0 + g * 0.7, cTop), cTop);
      c.quadraticCurveTo(sx((x0 + x1) * 0.5, y0 - t * 0.38), y0 - t * 0.38, sx(x1 - g * 0.7, cTop), cTop);
      c.lineTo(sx(x1 - t - g * 0.35, innerTopY), innerTopY);
      c.lineTo(sx(x0 + t + g * 0.35, innerTopY), innerTopY);
      c.closePath();
      c.fill();
    };
    const paintBotArch = (col) => {
      c.fillStyle = col;
      c.beginPath();
      c.moveTo(sx(x0 + t + g * 0.35, innerBotY), innerBotY);
      c.lineTo(sx(x1 - t - g * 0.35, innerBotY), innerBotY);
      c.lineTo(sx(x1 - g * 0.7, cBot), cBot);
      c.quadraticCurveTo(sx((x0 + x1) * 0.5, y1 + t * 0.38), y1 + t * 0.38, sx(x0 + g * 0.7, cBot), cBot);
      c.closePath();
      c.fill();
    };

    const polySegs = [
      null,
      [[x0, cTop + g * 0.75], [x0 + t, innerTopY + g * 0.75], [x0 + t, ym - g * 0.55], [x0, ym - g * 0.55]],
      [[x1, cTop + g * 0.75], [x1, ym - g * 0.55], [x1 - t, ym - g * 0.55], [x1 - t, innerTopY + g * 0.75]],
      [[x0, ym + g * 0.55], [x0 + t, ym + g * 0.55], [x0 + t, innerBotY - g * 0.75], [x0, cBot - g * 0.75]],
      [[x1 - t, ym + g * 0.55], [x1, ym + g * 0.55], [x1, cBot - g * 0.75], [x1 - t, innerBotY - g * 0.75]],
      null,
      [[ix0, innerTopY + g * 0.95], [ix1, innerTopY + g * 0.95], [ix1, ym - midHalf - g * 0.85], [ix0, ym - midHalf - g * 0.85]],
      [[ix0, ym - midHalf], [ix1, ym - midHalf], [ix1, ym + midHalf], [ix0, ym + midHalf]],
      [[ix0, ym + midHalf + g * 0.85], [ix1, ym + midHalf + g * 0.85], [ix1, innerBotY - g * 0.95], [ix0, innerBotY - g * 0.95]],
      [[rxStart, ym - midHalf], [rxEnd, ym - midHalf], [rxEnd, ym + midHalf], [rxStart, ym + midHalf]]
    ];

    // Pass 1: OFF Ghosts -> Pass 2: ON Ink
    if (!mask[0]) paintTopArch(ghostColor);
    if (!mask[5]) paintBotArch(ghostColor);
    c.fillStyle = ghostColor;
    polySegs.forEach((pts, idx) => { if (pts && !mask[idx]) fillSlantedPoly(c, pts, slantTan, cy); });

    if (mask[0]) paintTopArch(onColor);
    if (mask[5]) paintBotArch(onColor);
    c.fillStyle = onColor;
    polySegs.forEach((pts, idx) => { if (pts && mask[idx]) fillSlantedPoly(c, pts, slantTan, cy); });

    return { x0, x1, y0, y1, slantTan, isSharp, isFlat };
  }

  // Confirmed S2-R4 CAD Precision 2-Slot Solfège LCD Mask (Do, Re, Mi, Fa, So, La, Si — 7.5° Slant, 1.00×s Euclidean Miters)
  function lcdHexBarH(xL, xR, yC, halfT) {
    return [
      [xL, yC], [xL + halfT, yC - halfT], [xR - halfT, yC - halfT],
      [xR, yC], [xR - halfT, yC + halfT], [xL + halfT, yC + halfT]
    ];
  }

  function lcdHexBarV(xC, yT, yB, halfT) {
    return [
      [xC, yT], [xC + halfT, yT + halfT], [xC + halfT, yB - halfT],
      [xC, yB], [xC - halfT, yB - halfT], [xC - halfT, yT + halfT]
    ];
  }

  function drawRetroLcdSolfegeS8(c, cx, cy, hCap, noteStr, onColor, ghostColor) {
    const isSharp = noteStr.includes('♯') || noteStr.includes('#');
    const isFlat = noteStr.includes('♭');
    const clean = noteStr.replace(/[♯#♭]/g, '');
    const capCh = (clean.charAt(0) || 'D').toUpperCase();
    const vowCh = (clean.charAt(1) || 'o').toLowerCase();

    const slantTan = Math.tan((7.5 * Math.PI) / 180);
    const capW = hCap * 0.565;
    const gap1 = hCap * 0.090;
    const vowW = hCap * 0.468;
    const vowHRatio = 0.665;
    const totalW = capW + gap1 + vowW;

    const x0 = cx - totalW * 0.5;
    const x1 = x0 + capW;
    const yTop = cy - hCap * 0.5;
    const yBot = yTop + hCap;
    const ym = cy;

    const s = Math.max(1.05, hCap * 0.023);
    const h45 = s * Math.SQRT2 * 0.5;
    const T = Math.max(2.3, hCap * 0.120);
    const r = T * 0.5;
    const rMid = T * 0.46;
    const cxL = x0 + r, cxR = x1 - r, cxMid = (x0 + x1) * 0.5;
    const chamR = T * 0.95;

    // Capital Slot 1: Unbroken Bottom Bar + 45° Diamond Miters + Pointed V-M + S2-R4 Diagonal R-Leg
    const capTop = [
      [x0 + h45, yTop],
      [x1 - chamR, yTop],
      [x1 - chamR * 0.5 - h45 * 0.5, yTop + chamR * 0.5 - h45 * 0.5],
      [x1 - T - h45, yTop + T],
      [x0 + T + h45, yTop + T]
    ];
    const capBot = [
      [x0 + T + h45, yBot - T],
      [x1 - T - h45, yBot - T],
      [x1 - chamR * 0.5 - h45 * 0.5, yBot - chamR * 0.5 + h45 * 0.5],
      [x1 - chamR, yBot],
      [x0 + h45, yBot]
    ];
    const capTopL = [
      [x0, yTop + h45], [x0 + T, yTop + T + h45],
      [x0 + T, ym - r - h45], [cxL, ym - h45], [x0, ym - r - h45]
    ];
    const capBotL = [
      [x0, ym + r + h45], [cxL, ym + h45], [x0 + T, ym + r + h45],
      [x0 + T, yBot - T - h45], [x0, yBot - h45]
    ];
    const capTopR = [
      [x1 - T, yTop + T + h45],
      [x1 - chamR * 0.5 + h45 * 0.5, yTop + chamR * 0.5 + h45 * 0.5],
      [x1, yTop + chamR],
      [x1, ym - r - h45], [cxR, ym - h45], [x1 - T, ym - r - h45]
    ];
    const capBotR = [
      [x1 - T, ym + r + h45], [cxR, ym + h45], [x1, ym + r + h45],
      [x1, yBot - chamR],
      [x1 - chamR * 0.5 + h45 * 0.5, yBot - chamR * 0.5 - h45 * 0.5],
      [x1 - T, yBot - T - h45]
    ];
    const mLx = cxL + h45, mRx = cxR - h45;
    const capMid = [
      [mLx, ym], [mLx + rMid, ym - rMid], [mRx - rMid, ym - rMid],
      [mRx, ym], [mRx - rMid, ym + rMid], [mLx + rMid, ym + rMid]
    ];

    const mInL = x0 + T + s, mInR = x1 - T - s;
    const mCeilY = yTop + T + s, mFloorY = ym - rMid - s;
    const dxHalf = (cxMid - s * 0.5) - mInL, dyFull = mFloorY - mCeilY;
    const wM = T * 0.80, tipW = wM * 0.26;
    const slope = dyFull / Math.max(1, dxHalf - tipW);
    const bandH = Math.min(dyFull * 0.46, wM * Math.hypot(1, slope) * 0.92);
    const bandW = Math.min(dxHalf * 0.56, bandH / Math.max(0.5, slope));

    const capDiagML = [
      [mInL, mCeilY], [mInL + bandW, mCeilY],
      [cxMid - s * 0.5, mFloorY - bandH * 0.82], [cxMid - s * 0.5, mFloorY],
      [cxMid - s * 0.5 - tipW, mFloorY], [mInL, mCeilY + bandH]
    ];
    const capDiagMR = [
      [mInR, mCeilY], [mInR, mCeilY + bandH],
      [cxMid + s * 0.5 + tipW, mFloorY], [cxMid + s * 0.5, mFloorY],
      [cxMid + s * 0.5, mFloorY - bandH * 0.82], [mInR - bandW, mCeilY]
    ];

    // Confirmed S2-R4 sleek wide-angle short diagonal R-leg (unbroken bottom bar!)
    const rCeilY = ym + rMid + s, rFloorY = yBot - T - s, rInR = x1 - T - s;
    const rW = T * 0.86;
    const xTop0 = x0 + T + s + (rInR - (x0 + T + s)) * 0.04;
    const xTop1 = xTop0 + rW * 1.12;
    const xBot1 = rInR, xBot0 = xBot1 - rW * 1.08;
    const capDiagRLeg = [
      [xTop0, rCeilY], [xTop1, rCeilY],
      [xBot1, rFloorY - rW * 0.42], [xBot1, rFloorY], [xBot0, rFloorY]
    ];

    const cOn = {
      'D': [1, 1, 1, 1, 1, 1, 0, 0, 0, 0],
      'R': [1, 1, 1, 1, 0, 0, 1, 0, 0, 1],
      'M': [0, 1, 1, 1, 1, 0, 0, 1, 1, 0],
      'F': [1, 1, 0, 1, 0, 0, 1, 0, 0, 0],
      'S': [1, 1, 0, 0, 1, 1, 1, 0, 0, 0],
      'L': [0, 1, 0, 1, 0, 1, 0, 0, 0, 0]
    }[capCh] || [1, 1, 1, 1, 1, 1, 0, 0, 0, 0];

    const capSegs = [
      { on: Boolean(cOn[0]), pts: capTop },
      { on: Boolean(cOn[1]), pts: capTopL },
      { on: Boolean(cOn[2]), pts: capTopR },
      { on: Boolean(cOn[3]), pts: capBotL },
      { on: Boolean(cOn[4]), pts: capBotR },
      { on: Boolean(cOn[5]), pts: capBot },
      { on: Boolean(cOn[6]), pts: capMid },
      { on: Boolean(cOn[7]), pts: capDiagML },
      { on: Boolean(cOn[8]), pts: capDiagMR },
      { on: Boolean(cOn[9]), pts: capDiagRLeg }
    ];

    // Lowercase Slot 2: L1-S2 Hexagonal '8' + Shared Left-Wall 'i' + Standard Lowered Crystal Dot
    const vx0 = x1 + gap1;
    const vx1 = vx0 + vowW;
    const vyTop = yBot - hCap * vowHRatio;
    const vyBot = yBot;
    const Tv = Math.max(2.0, hCap * 0.104);
    const rv = Tv * 0.5;
    const rvMid = Tv * 0.46;
    const sv = Math.max(0.95, s * 0.90);
    const hv45 = sv * Math.SQRT2 * 0.5;

    const vcxL = vx0 + rv, vcxR = vx1 - rv;
    const vcyT = vyTop + rv, vcyB = vyBot - rv, vcyM = (vyTop + vyBot) * 0.5;
    // Confirmed D-6 5-Vertex Nib Crystal Dot (flat horizontal top + 45° ∨ bottom chevron matching i-stem's ∧)
    const dotR = rv * 1.04;
    const dotTopH = dotR * 0.72;
    const dotCy = vyTop - Tv * 1.25;

    const vm = {
      'o': [1, 0, 1,  1, 1, 1, 1,  0],
      'e': [1, 1, 1,  1, 1, 1, 0,  0],
      'a': [1, 1, 1,  0, 1, 1, 1,  0],
      'i': [0, 0, 0,  1, 1, 0, 0,  1]
    }[vowCh] || [1, 0, 1, 1, 1, 1, 1, 0];

    const vowSegs = [
      { on: Boolean(vm[0]), pts: lcdHexBarH(vcxL + hv45, vcxR - hv45, vcyT, rv) },
      { on: Boolean(vm[1]), pts: lcdHexBarH(vcxL + hv45, vcxR - hv45, vcyM, rvMid) },
      { on: Boolean(vm[2]), pts: lcdHexBarH(vcxL + hv45, vcxR - hv45, vcyB, rv) },
      { on: Boolean(vm[3]), pts: lcdHexBarV(vcxL, vcyT + hv45, vcyM - hv45, rv) },
      { on: Boolean(vm[4]), pts: lcdHexBarV(vcxL, vcyM + hv45, vcyB - hv45, rv) },
      { on: Boolean(vm[5]), pts: lcdHexBarV(vcxR, vcyT + hv45, vcyM - hv45, rv) },
      { on: Boolean(vm[6]), pts: lcdHexBarV(vcxR, vcyM + hv45, vcyB - hv45, rv) },
      { on: Boolean(vm[7]), pts: [
        [vcxL - dotR, dotCy - dotTopH],
        [vcxL + dotR, dotCy - dotTopH],
        [vcxL + dotR, dotCy + dotR * 0.22],
        [vcxL, dotCy + dotR * 1.22],
        [vcxL - dotR, dotCy + dotR * 0.22]
      ]}
    ];

    const allSegs = capSegs.concat(vowSegs);
    // Pass 1: OFF Ghosts -> Pass 2: ON Ink
    c.fillStyle = ghostColor;
    allSegs.forEach(sg => { if (!sg.on) fillSlantedPoly(c, sg.pts, slantTan, cy); });
    c.fillStyle = onColor;
    allSegs.forEach(sg => { if (sg.on) fillSlantedPoly(c, sg.pts, slantTan, cy); });

    return { x0, x1: vx1, y0: yTop, y1: yBot, slantTan, isSharp, isFlat };
  }

  // Precision 6-Vertex Hexagonal Crystal 7-Segment Digit (7.5° Slant + 2-Pass Ghost Rendering)
  const LCD_DIGIT_7SEG_MAP = {
    '0': [1, 1, 1, 0, 1, 1, 1],
    '1': [0, 0, 1, 0, 0, 1, 0],
    '2': [1, 0, 1, 1, 1, 0, 1],
    '3': [1, 0, 1, 1, 0, 1, 1],
    '4': [0, 1, 1, 1, 0, 1, 0],
    '5': [1, 1, 0, 1, 0, 1, 1],
    '6': [1, 1, 0, 1, 1, 1, 1],
    '7': [1, 0, 1, 0, 0, 1, 0],
    '8': [1, 1, 1, 1, 1, 1, 1],
    '9': [1, 1, 1, 1, 0, 1, 1]
  };

  function drawBeveled7SegDigit(c, cx, cy, h, digitChar, onColor, ghostColor, slantDeg = 7.5) {
    const w = h * 0.56;
    const t = Math.max(2.0, h * 0.134);
    const r = t * 0.5;
    const g45 = Math.max(0.82, h * 0.025) * Math.SQRT2 * 0.5;
    const slantTan = slantDeg ? Math.tan((slantDeg * Math.PI) / 180) : 0;

    const x1 = cx - w * 0.5 + r;
    const x2 = cx + w * 0.5 - r;
    const y1 = cy - h * 0.5 + r;
    const y2 = cy;
    const y3 = cy + h * 0.5 - r;

    const mask = (digitChar !== null && digitChar !== undefined && LCD_DIGIT_7SEG_MAP[String(digitChar)])
      ? LCD_DIGIT_7SEG_MAP[String(digitChar)]
      : [0, 0, 0, 0, 0, 0, 0];

    const polys = [
      lcdHexBarH(x1 + g45, x2 - g45, y1, r),
      lcdHexBarV(x1, y1 + g45, y2 - g45, r),
      lcdHexBarV(x2, y1 + g45, y2 - g45, r),
      lcdHexBarH(x1 + g45, x2 - g45, y2, r * 0.94),
      lcdHexBarV(x1, y2 + g45, y3 - g45, r),
      lcdHexBarV(x2, y2 + g45, y3 - g45, r),
      lcdHexBarH(x1 + g45, x2 - g45, y3, r)
    ];

    c.fillStyle = ghostColor;
    polys.forEach((pts, i) => { if (!mask[i]) fillSlantedPoly(c, pts, slantTan, cy); });
    c.fillStyle = onColor;
    polys.forEach((pts, i) => { if (mask[i]) fillSlantedPoly(c, pts, slantTan, cy); });
  }

  // Single-Call Non-Self-Intersecting Compound Sharp (♯) -> Zero intersection double-darkening!
  function drawLcdEngravedSharp(c, xLeft, yTop, hSharp, isLit, onColor, ghostColor, slantTan, refCy) {
    const w = hSharp * 0.68;
    const vT = Math.max(1.5, hSharp * 0.115);
    const hT = Math.max(1.9, hSharp * 0.148);
    const tilt = hSharp * 0.11;
    const k = tilt / Math.max(1, w);

    const xR = xLeft + w;
    const u0 = xLeft + w * 0.22, u1 = u0 + vT;
    const u2 = xLeft + w * 0.66, u3 = u2 + vT;
    const t1Top = yTop + hSharp * 0.05, t1Bot = yTop + hSharp;
    const t2Top = yTop, t2Bot = yTop + hSharp * 0.95;
    const y1 = (x) => yTop + hSharp * 0.34 - k * (x - xLeft);
    const y2 = (x) => yTop + hSharp * 0.65 - k * (x - xLeft);
    const sx = (x, y) => x + (refCy - y) * slantTan;

    const outerPts = [
      [u0, t1Top], [u1, t1Top],
      [u1, y1(u1)], [u2, y1(u2)],
      [u2, t2Top], [u3, t2Top],
      [u3, y1(u3)], [xR, y1(xR)], [xR, y1(xR) + hT], [u3, y1(u3) + hT],
      [u3, y2(u3)], [xR, y2(xR)], [xR, y2(xR) + hT], [u3, y2(u3) + hT],
      [u3, t2Bot], [u2, t2Bot],
      [u2, y2(u2) + hT], [u1, y2(u1) + hT],
      [u1, t1Bot], [u0, t1Bot],
      [u0, y2(u0) + hT], [xLeft, y2(xLeft) + hT], [xLeft, y2(xLeft)], [u0, y2(u0)],
      [u0, y1(u0) + hT], [xLeft, y1(xLeft) + hT], [xLeft, y1(xLeft)], [u0, y1(u0)]
    ];
    const holePts = [
      [u1, y1(u1) + hT], [u2, y1(u2) + hT],
      [u2, y2(u2)], [u1, y2(u1)]
    ];

    c.fillStyle = isLit ? onColor : ghostColor;
    c.beginPath();
    outerPts.forEach((p, idx) => {
      const px = sx(p[0], p[1]);
      if (idx === 0) c.moveTo(px, p[1]); else c.lineTo(px, p[1]);
    });
    c.closePath();
    holePts.forEach((p, idx) => {
      const px = sx(p[0], p[1]);
      if (idx === 0) c.moveTo(px, p[1]); else c.lineTo(px, p[1]);
    });
    c.closePath();
    c.fill('evenodd');
  }

  // True Musical Curved Flat (♭): Tall slender stem + pointed teardrop belly with evenodd cutout
  function drawLcdMusicalCurvedFlat(c, xLeft, yTop, hFlat, isLit, onColor, ghostColor, slantTan, refCy) {
    const w = hFlat * 0.56;
    const stemW = Math.max(1.8, w * 0.22);
    const yBot = yTop + hFlat;
    const yJoin = yTop + hFlat * 0.43;

    c.save();
    c.transform(1, 0, -slantTan, 1, refCy * slantTan, 0);
    c.fillStyle = isLit ? onColor : ghostColor;

    c.beginPath();
    c.moveTo(xLeft, yTop + stemW * 0.45);
    c.lineTo(xLeft + stemW, yTop);
    c.lineTo(xLeft + stemW, yJoin + hFlat * 0.05);
    c.bezierCurveTo(
      xLeft + w * 0.54, yJoin - hFlat * 0.11,
      xLeft + w * 1.04, yJoin - hFlat * 0.01,
      xLeft + w * 1.02, yJoin + hFlat * 0.19
    );
    c.bezierCurveTo(
      xLeft + w * 1.00, yJoin + hFlat * 0.37,
      xLeft + w * 0.46, yBot - hFlat * 0.12,
      xLeft + stemW * 0.35, yBot
    );
    c.lineTo(xLeft, yBot);
    c.closePath();

    const ix0 = xLeft + stemW;
    c.moveTo(ix0, yJoin + hFlat * 0.13);
    c.bezierCurveTo(
      xLeft + w * 0.50, yJoin + hFlat * 0.02,
      xLeft + w * 0.73, yJoin + hFlat * 0.09,
      xLeft + w * 0.71, yJoin + hFlat * 0.21
    );
    c.bezierCurveTo(
      xLeft + w * 0.69, yJoin + hFlat * 0.32,
      xLeft + w * 0.38, yBot - hFlat * 0.16,
      ix0, yBot - hFlat * 0.11
    );
    c.closePath();

    c.fill('evenodd');
    c.restore();
  }

  function renderFrame(now) {
    const dt = Math.min(0.05, (now - lastTs) / 1000);
    lastTs = now;

    const isProPaused = (state.appMode === 'pro' && state.tunerMuted);

    if (state.inputSource === 'mic' && state.nativeEngineRunning) {
      if (now - lastNativePollTs >= 10) {
        lastNativePollTs = now;
        pollNativeBridgeFrame();
      }
      const renderHoldMs = (state.targetFreq > 1150) ? ((state.nativeNoteStreak >= 2) ? 950 : 280) : 360;
      if (state.nativeSignalActive && (now - state.nativeLastTrackTs > renderHoldMs)) {
        state.nativeSignalActive = false;
        state.nativeClarity = 0;
        state.nativeHarmonics = [null, null, null, null];
        canvasDirty = true;
      }
    }

    if (isProPaused && !canvasDirty) {
      requestAnimationFrame(renderFrame);
      return;
    }

    const isNativeLive = (state.inputSource === 'mic' && state.nativeEngineRunning);
    const isNativeIdle = (isNativeLive && !state.nativeSignalActive);
    const activeInfo = getActivePresetInfo();
    const isPolyActive = (state.resolvedMode === 'POLY' && activeInfo.polyAllowed && activeInfo.strings.length > 0);

    if (isPolyActive && isNativeLive && !canvasDirty) {
      requestAnimationFrame(renderFrame);
      return;
    }

    if (!isPolyActive && isNativeIdle && !canvasDirty) {
      const bandSettled =
        Math.abs(state.nativeBandAlpha[0] - 0.22) < 0.003 &&
        Math.abs(state.nativeBandAlpha[1] - 0.22) < 0.003 &&
        Math.abs(state.nativeBandAlpha[2] - 0.22) < 0.003 &&
        Math.abs(state.nativeBandAlpha[3] - 0.22) < 0.003;
      if (Math.abs(state.strobeLiveAlpha - 0.22) < 0.003 &&
          Math.abs(state.displayCent) < 0.005 &&
          Math.abs(state.basicNeedleCent) < 0.005 &&
          state.basicSnapWeight < 0.003 &&
          bandSettled) {
        requestAnimationFrame(renderFrame);
        return;
      }
    }
    if (!isNativeLive) {
      state.strobeLiveAlpha = 1.0;
    } else if (!isProPaused) {
      const targetAlpha = state.nativeSignalActive
        ? Math.min(1.0, 0.56 + 0.44 * (state.nativeClarity || 0.8))
        : 0.22;
      const rateAlpha = (targetAlpha > state.strobeLiveAlpha) ? 0.44 : 0.11;
      state.strobeLiveAlpha += (targetAlpha - state.strobeLiveAlpha) * rateAlpha;
    }

    const taperStrobeCents = (c) => {
      const ac = Math.abs(c);
      if (ac < 0.09) return 0;
      if (ac < 0.24) return c * ((ac - 0.09) / 0.15);
      return c;
    };
    if (!isProPaused) {
      const targetDisplayCent = isNativeIdle ? 0 : state.centDiff;
      // Single-frame VSync visual interpolation (no sluggish multi-stage JS EMA stacking)
      const alpha = isNativeLive
        ? (isNativeIdle ? 0.18 : 0.72)
        : 0.26;
      state.displayCent += (targetDisplayCent - state.displayCent) * alpha;
      if (state.inputSource === 'sim') {
        state.proCentSmoothed = state.displayCent;
        state.proReadoutCent = state.displayCent;
        if (state.targetFreq > 0) {
          state.detectedFreq = state.targetFreq * Math.pow(2, state.proReadoutCent / 1200);
        }
        state.lastProReadoutTs = now;
      } else if (!isNativeIdle) {
        state.proCentSmoothed = state.displayCent;
        const effPrec = getEffectiveProCentPrecision();
        const cadenceMs = (effPrec === '0.01') ? 110 : (effPrec === '1' ? 80 : 85);
        if (now - state.lastProReadoutTs >= cadenceMs) {
          // Schmitt-trigger digit deadband prevents boundary toggling across 1c, 0.1c, and 0.01c modes
          const hyst = (effPrec === '0.01') ? 0.008 : (effPrec === '1' ? 0.52 : 0.055);
          if (Math.abs(state.proCentSmoothed) < hyst) {
            state.proReadoutCent = 0;
          } else if (Math.abs(state.proCentSmoothed - state.proReadoutCent) >= hyst) {
            state.proReadoutCent = state.proCentSmoothed;
          }
          if (state.targetFreq > 0) {
            state.detectedFreq = state.targetFreq * Math.pow(2, state.proReadoutCent / 1200);
          }
          state.lastProReadoutTs = now;
        }
      }

      const dead = taperStrobeCents(state.displayCent);
      // Acoustic beat calibration (~0.22 beats/sec per cent on 1f, 1f:2f:3f:4f independent harmonic tracking)
      const STROBE_SEGS_PRO = [24, 32, 40, 48];
      const STROBE_SEGS_BASIC = [26, 36];
      const activeSegs = state.appMode === 'pro' ? STROBE_SEGS_PRO : STROBE_SEGS_BASIC;
      const baseBeatsPerSec = dead * 0.22;
      const PRO_LAMBDA_PX = [30, 22, 17, 13];
      const MAX_BARS_PER_SEC = 13.5;
      const useNativePartials = (state.inputSource === 'mic' && state.nativeEngineRunning);
      for (let k = 0; k < 4; k++) {
        const segCount = activeSegs[k] || STROBE_SEGS_PRO[k];
        let rawBarsPerSec = isNativeIdle ? 0 : baseBeatsPerSec * (k + 1);
        if (useNativePartials) {
          const nh = !isNativeIdle ? state.nativeHarmonics[k] : null;
          let targetBandA = 0.22;
          if (!isNativeIdle) {
            if (nh && (nh.status === 'tracked' || (nh.confidence || 0) > 0.08)) {
              const conf = Math.max(0, Math.min(1, typeof nh.confidence === 'number' ? nh.confidence : 0.78));
              targetBandA = 0.26 + 0.74 * conf;
            } else {
              targetBandA = 0.26;
            }
          }
          state.nativeBandAlpha[k] += (targetBandA - state.nativeBandAlpha[k]) * 0.22;
          if (nh && nh.status === 'tracked') {
            state.nativeDisplayHarmCents[k] += (nh.cents - state.nativeDisplayHarmCents[k]) * 0.74;
            const hDead = taperStrobeCents(state.nativeDisplayHarmCents[k]);
            rawBarsPerSec = (hDead * 0.22) * (k + 1);
          } else if (!isNativeIdle) {
            state.nativeDisplayHarmCents[k] += (state.displayCent - state.nativeDisplayHarmCents[k]) * 0.74;
            rawBarsPerSec = baseBeatsPerSec * (k + 1);
          } else {
            state.nativeDisplayHarmCents[k] *= 0.88;
            rawBarsPerSec = 0;
          }
        } else {
          state.nativeBandAlpha[k] = 1.0;
        }
        const safeBarsPerSec = MAX_BARS_PER_SEC * Math.tanh(rawBarsPerSec / MAX_BARS_PER_SEC);
        if (k === 0 && pendingTrace && useNativePartials && !isNativeIdle) {
          // 1 = tracked 1f, 2 = main pitch fallback, 0 = no band update.
          traceBandSource = (state.nativeHarmonics[0] && state.nativeHarmonics[0].status === 'tracked') ? 1 : 2;
          traceBandSpeed = safeBarsPerSec;
        }
        const angVelRadPerSec = safeBarsPerSec * ((Math.PI * 2) / segCount);
        state.phases[k] = (state.phases[k] + angVelRadPerSec * dt) % (Math.PI * 2);
        const pxVelPerSec = safeBarsPerSec * PRO_LAMBDA_PX[k];
        state.scrollPx[k] = (state.scrollPx[k] + pxVelPerSec * dt) % 100000;
      }
    }

    const { W, H } = syncCanvasSize();
    ctx.clearRect(0, 0, W, H);
    ctx.lineCap = 'butt';
    ctx.lineJoin = 'miter';

    const info = activeInfo;
    const sObj = info.strings[state.selectedStrIdx];
    const shift = sObj ? getStringSemitoneShift(info.presetKey, state.selectedStrIdx) : 0;
    const alias = (sObj && shift === 0) ? (sObj.alias || '') : '';
    const transSemi = getActiveTranspositionSemi(info);
    const fp = formatNote(state.detectedMidi - transSemi, alias);
    const strNum = sObj ? sObj.num : null;
    const signalValid = !isNativeLive || state.nativeSignalActive;
    if (!signalValid || Math.abs(state.targetFreq - state.lastLockTargetHz) > 0.05) {
      state.basicLockLatched = false;
      state.proLockLatched = false;
      state.proStringLockLatched = false;
      state.inTuneHoldSec = 0;
      state.lastLockTargetHz = state.targetFreq;
    }
    const absDispCent = Math.abs(state.displayCent);
    const basicThresh = getBasicLockThresholdCents();
    const basicHyst = (state.inputSource === 'sim') ? 0 : 0.45;
    if (!signalValid) {
      state.basicLockLatched = false;
    } else if (absDispCent <= basicThresh) {
      state.basicLockLatched = true;
    } else if (absDispCent > basicThresh + basicHyst) {
      state.basicLockLatched = false;
    }
    const basicLocked = signalValid && state.basicLockLatched;

    // Item 4: ~100ms (tau = 36ms -> 94% in 100ms) magnetic needle snap to 0¢ + smooth release
    const snapPullActive = (state.appMode === 'basic' && state.basicNeedleSnap && !state.basicStrobe && basicLocked);
    const snapTau = snapPullActive ? 0.036 : 0.042;
    const snapStep = 1 - Math.exp(-Math.max(0.004, dt) / snapTau);
    const targetNeedleCent = snapPullActive ? 0 : (isNativeIdle ? 0 : state.displayCent);
    state.basicNeedleCent += (targetNeedleCent - state.basicNeedleCent) * snapStep;
    state.basicSnapWeight += ((snapPullActive ? 1 : 0) - state.basicSnapWeight) * snapStep;

    const proThresh = getProLockThresholdCents();
    const rawProHyst = 0.35;
    const proHyst = (state.inputSource === 'sim' || proThresh <= 0) ? 0 : Math.min(rawProHyst, proThresh * 0.65);
    if (!signalValid || proThresh <= 0) {
      state.proLockLatched = false;
    } else if (absDispCent <= proThresh) {
      state.proLockLatched = true;
    } else if (absDispCent > proThresh + proHyst) {
      state.proLockLatched = false;
    }
    const proLocked = signalValid && proThresh > 0 && state.proLockLatched;

    // Pro string-button green threshold uses user In-Tune Color threshold if > 0, else ±1.0¢ when Pro Green String is enabled
    const proStrThresh = proThresh > 0 ? proThresh : 1.0;
    const proStrHyst = (state.inputSource === 'sim') ? 0 : Math.min(0.35, proStrThresh * 0.65);
    if (!signalValid) {
      state.proStringLockLatched = false;
    } else if (absDispCent <= proStrThresh) {
      state.proStringLockLatched = true;
    } else if (absDispCent > proStrThresh + proStrHyst) {
      state.proStringLockLatched = false;
    }
    const proStringLocked = signalValid && state.proStringLockLatched;

    // Item 5: Track per-string tuned completion (>= 0.40s steady in-tune hold; clears if re-plucked out of tune)
    const activeModeLocked = (state.appMode === 'basic') ? basicLocked : proStringLocked;
    const activeModeThresh = (state.appMode === 'basic') ? basicThresh : proStrThresh;
    if (!isProPaused && info.strings.length > 0 && state.resolvedMode !== 'POLY' && signalValid) {
      const curIdx = state.selectedStrIdx;
      if (activeModeLocked) {
        if (state.inTuneHoldIdx !== curIdx) {
          state.inTuneHoldIdx = curIdx;
          state.inTuneHoldSec = dt;
        } else {
          state.inTuneHoldSec += dt;
        }
        if (state.inTuneHoldSec >= 0.40 && info.presetKey) {
          if (!state.tunedStringsByPreset[info.presetKey]) state.tunedStringsByPreset[info.presetKey] = {};
          state.tunedStringsByPreset[info.presetKey][curIdx] = true;
        }
      } else {
        state.inTuneHoldSec = 0;
        if (absDispCent > activeModeThresh + 1.5 && info.presetKey &&
            state.tunedStringsByPreset[info.presetKey] && state.tunedStringsByPreset[info.presetKey][curIdx]) {
          delete state.tunedStringsByPreset[info.presetKey][curIdx];
        }
      }
    }

    if (state.resolvedMode === 'POLY' && info.polyAllowed && info.strings.length > 0) {
      drawPolyLanes(W, H, info, now);
    } else if (state.appMode === 'pro') {
      drawProFourStageStrobeArc(W, H, fp, strNum, proLocked, info);
    } else {
      drawBasicTunerScreen(W, H, fp, strNum, info, basicLocked);
    }
    syncTunedStringGreenDOM(info, state.selectedStrIdx, activeModeLocked);
    canvasDirty = false;
    if (pendingTrace) {
      observeTrace(pendingTrace, 4);
      pendingTrace = null;
    }

    requestAnimationFrame(renderFrame);
  }

  function drawCurvedStrobeBands(cx, cy, bands, halfAngle, isLocked, lockColor) {
    ctx.lineCap = 'butt';
    const aStart = -Math.PI / 2 - halfAngle;
    const aEnd = -Math.PI / 2 + halfAngle;

    bands.forEach((b, bIdx) => {
      const rMid = (b.rOut + b.rIn) * 0.5;
      const thick = b.rOut - b.rIn;

      ctx.beginPath();
      ctx.arc(cx, cy, rMid, aStart, aEnd);
      ctx.strokeStyle = b.trackBg;
      ctx.lineWidth = thick;
      ctx.stroke();

      ctx.save();
      ctx.beginPath();
      ctx.arc(cx, cy, b.rOut, aStart, aEnd, false);
      ctx.arc(cx, cy, b.rIn, aEnd, aStart, true);
      ctx.closePath();
      ctx.clip();

      const segStep = (Math.PI * 2) / b.segs;
      const firstIdx = Math.floor((aStart - b.phase) / segStep) - 1;
      const lastIdx = Math.ceil((aEnd - b.phase) / segStep) + 1;

      const bConfA = (state.nativeBandAlpha[bIdx] !== undefined) ? state.nativeBandAlpha[bIdx] : 1;
      ctx.globalAlpha = isLocked ? state.strobeLiveAlpha : Math.max(0.22, state.strobeLiveAlpha * bConfA);
      ctx.strokeStyle = isLocked ? lockColor : b.barColor;
      ctx.lineWidth = thick - 1.5;
      for (let i = firstIdx; i <= lastIdx; i++) {
        const s0 = b.phase + i * segStep;
        const s1 = s0 + segStep * 0.5;
        ctx.beginPath();
        ctx.arc(cx, cy, rMid, s0, s1);
        ctx.stroke();
      }
      ctx.restore();

      if (b.label) {
        const lx = cx + Math.cos(aStart - 0.055) * rMid;
        const ly = cy + Math.sin(aStart - 0.055) * rMid;
        ctx.fillStyle = b.labelColor || '#64748b';
        ctx.font = '800 9.5px system-ui, sans-serif';
        ctx.textAlign = 'right';
        ctx.textBaseline = 'middle';
        ctx.fillText(b.label, lx, ly);
      }
    });

    const topR = bands[0].rOut + 4;
    const botR = bands[bands.length - 1].rIn - 4;
    ctx.fillStyle = isLocked ? lockColor : (bands[0].fiducialColor || '#f8fafc');

    ctx.beginPath();
    ctx.moveTo(cx, cy - topR + 5);
    ctx.lineTo(cx - 5.5, cy - topR - 3);
    ctx.lineTo(cx + 5.5, cy - topR - 3);
    ctx.closePath();
    ctx.fill();

    ctx.beginPath();
    ctx.moveTo(cx, cy - botR - 5);
    ctx.lineTo(cx - 4.5, cy - botR + 3);
    ctx.lineTo(cx + 4.5, cy - botR + 3);
    ctx.closePath();
    ctx.fill();
  }

  function drawBasicTunerScreen(W, H, fp, strNum, info, isLocked) {
    const model = state.basicModel;
    const isLcd = model === 'clip-lcd';
    const isOled = model === 'clip-oled';
    const isLightBg = (rootEl.dataset.background === 'light' || rootEl.dataset.background === 'mid-light');
    const pal = THEMES[(state.screenTheme === 'paper' || state.screenTheme === 'lightcolor') ? 'cyan' : state.screenTheme] || THEMES.cyan;

    const cx = W * 0.5;
    const halfAngle = Math.min(0.86, Math.max(0.66, (W / H) * 0.36));
    const R = Math.min((W * 0.44) / Math.sin(halfAngle), H * 1.18);
    const arcTopY = Math.max(12, Math.min(24, H * 0.115));
    const cy = arcTopY + R;

    const hostWrap = document.getElementById('basicCanvasHost');
    if (hostWrap) {
      hostWrap.classList.toggle('is-lcd-locked', Boolean(isLcd && isLocked));
    }

    if (isOled || isLcd) {
      const metaInk = isLcd ? '#17211e' : 'rgba(226, 232, 240, 0.78)';
      ctx.fillStyle = metaInk;
      ctx.font = '850 11.5px system-ui, sans-serif';
      ctx.textAlign = 'left';
      ctx.textBaseline = 'top';
      ctx.fillText('440Hz', 16, 11);
      ctx.textAlign = 'right';
      ctx.fillText(info.lcdMode || info.instName.toUpperCase(), W - 16, 11);
    }

    const basicIdle = (state.inputSource === 'mic' && state.nativeEngineRunning && !state.nativeSignalActive);
    const showBasicNeedle = !basicIdle || Boolean(state.basicIdleNeedle);
    const clampedCent = Math.max(-50, Math.min(50, state.displayCent));
    const needleCent = Math.max(-50, Math.min(50, state.basicNeedleSnap ? state.basicNeedleCent : state.displayCent));
    const snapW = state.basicNeedleSnap ? Math.max(0, Math.min(1, state.basicSnapWeight || 0)) : 0;

    // Strobe Mode runs ONLY in Smart & Clip-OLED (never in Clip-LCD!)
    if (state.basicStrobe && !isLcd) {
      const bandThick = Math.max(14, Math.min(24, H * 0.10));
      const trackBg = (isOled || !isLightBg) ? 'rgba(255,255,255,0.07)' : 'rgba(15,23,42,0.09)';
      const fidCol = (isOled || !isLightBg) ? '#f8fafc' : '#0f172a';

      drawCurvedStrobeBands(cx, cy, [
        { rOut: R, rIn: R - bandThick, segs: 26, phase: state.phases[0], trackBg, barColor: pal.pri, label: '1f', labelColor: fidCol, fiducialColor: fidCol },
        { rOut: R - bandThick - 4, rIn: R - bandThick * 2 - 4, segs: 36, phase: state.phases[1], trackBg, barColor: pal.sec, label: '2f', labelColor: fidCol }
      ], halfAngle, isLocked, pal.lock);
    } else if (isOled) {
      // Crisp Radial Trapezoid Wedge OLED Segments (zero round-cap circle overlap!)
      const segCount = 25;
      const bandH = Math.max(15, Math.min(25, H * 0.12));
      const rOutBase = R - 2;
      const rInBase = rOutBase - bandH;
      const segSpan = (halfAngle * 2) / segCount;

      for (let i = 0; i < segCount; i++) {
        const idx = i - 12;
        const segCent = (idx / 12) * 50;
        const halfW = segSpan * (idx === 0 ? 0.36 : 0.335);
        const a0 = -Math.PI / 2 + idx * segSpan - halfW;
        const a1 = -Math.PI / 2 + idx * segSpan + halfW;

        // Center 0¢ target block extends slightly taller top & bottom for clear visual lock target
        const segOut = (idx === 0) ? (rOutBase + 3) : rOutBase;
        const segIn = (idx === 0) ? (rInBase - 3) : rInBase;

        let active = false;
        if (!basicIdle) {
          if (idx === 0) active = isLocked;
          else if (idx < 0 && clampedCent < 0 && clampedCent <= segCent + 2) active = true;
          else if (idx > 0 && clampedCent > 0 && clampedCent >= segCent - 2) active = true;
        }

        let col = '#38bdf8';
        if (idx === 0) col = '#4ade80';
        else if (idx < 0) col = idx < -8 ? '#fb923c' : '#38bdf8';
        else col = idx > 8 ? '#f43f5e' : '#facc15';

        ctx.beginPath();
        ctx.arc(cx, cy, segOut, a0, a1, false);
        ctx.arc(cx, cy, segIn, a1, a0, true);
        ctx.closePath();
        ctx.fillStyle = col;
        ctx.globalAlpha = active ? 0.96 : (idx === 0 ? 0.32 : 0.15);
        ctx.fill();
      }
      ctx.globalAlpha = 1;

      if (showBasicNeedle) {
        const needleAng = -Math.PI / 2 + (needleCent / 50) * halfAngle;
        const nColor = basicIdle ? '#94a3b8' : (isLocked ? '#4ade80' : (clampedCent < 0 ? '#38bdf8' : '#fb923c'));
        const innerNeedleR = rInBase - Math.max(14, Math.min(24, H * 0.095));
        ctx.strokeStyle = nColor;
        ctx.lineWidth = 3.2 + 1.55 * snapW;
        ctx.lineCap = 'round';
        ctx.beginPath();
        ctx.moveTo(cx + Math.cos(needleAng) * innerNeedleR, cy + Math.sin(needleAng) * innerNeedleR);
        ctx.lineTo(cx + Math.cos(needleAng) * (rOutBase + 3.5), cy + Math.sin(needleAng) * (rOutBase + 3.5));
        ctx.stroke();

        ctx.beginPath();
        ctx.arc(cx + Math.cos(needleAng) * innerNeedleR, cy + Math.sin(needleAng) * innerNeedleR, 3.6 + 0.95 * snapW, 0, Math.PI * 2);
        ctx.fillStyle = nColor;
        ctx.fill();
        ctx.lineCap = 'butt';
      }

      ctx.save();
      ctx.fillStyle = 'rgba(255,255,255,0.035)';
      ctx.beginPath();
      ctx.moveTo(0, 0); ctx.lineTo(W * 0.48, 0); ctx.lineTo(W * 0.24, H); ctx.lineTo(0, H);
      ctx.closePath();
      ctx.fill();
      ctx.restore();
    } else if (isLcd) {
      const rArc = R - 6;
      ctx.beginPath();
      ctx.arc(cx, cy, rArc, -Math.PI / 2 - halfAngle, -Math.PI / 2 + halfAngle);
      ctx.strokeStyle = '#141e1b';
      ctx.lineWidth = 2.2;
      ctx.stroke();

      for (let c = -50; c <= 50; c += 5) {
        const ang = -Math.PI / 2 + (c / 50) * halfAngle;
        const isMaj = (c % 10 === 0);
        const len = c === 0 ? 18 : (isMaj ? 12 : 7);
        ctx.beginPath();
        ctx.moveTo(cx + Math.cos(ang) * (rArc - len), cy + Math.sin(ang) * (rArc - len));
        ctx.lineTo(cx + Math.cos(ang) * rArc, cy + Math.sin(ang) * rArc);
        ctx.strokeStyle = Math.abs(c) >= 45 ? '#991b1b' : '#141e1b';
        ctx.lineWidth = isMaj ? 2.2 : 1.3;
        ctx.stroke();
      }

      const lAng = -Math.PI / 2 - halfAngle;
      const rAng = -Math.PI / 2 + halfAngle;
      ctx.font = '800 12px system-ui, sans-serif';
      ctx.fillStyle = '#991b1b';
      ctx.textAlign = 'center';
      ctx.fillText('-50', cx + Math.cos(lAng) * (rArc - 24), cy + Math.sin(lAng) * (rArc - 24));
      ctx.fillText('+50', cx + Math.cos(rAng) * (rArc - 24), cy + Math.sin(rAng) * (rArc - 24));
      ctx.fillStyle = '#15803d';
      ctx.fillText('0', cx, arcTopY - 6);

      if (showBasicNeedle) {
        const nAng = -Math.PI / 2 + (needleCent / 50) * halfAngle;
        const perp = nAng + Math.PI / 2;
        const tipX = cx + Math.cos(nAng) * (rArc - 1);
        const tipY = cy + Math.sin(nAng) * (rArc - 1);
        const baseR = rArc - Math.max(36, H * 0.20);
        const bx = cx + Math.cos(nAng) * baseR;
        const by = cy + Math.sin(nAng) * baseR;
        const tipHalf = 3.5 + 1.25 * snapW;
        const baseHalf = 1.6 + 0.85 * snapW;
        ctx.fillStyle = (!basicIdle && isLocked) ? '#16a34a' : '#141e1b';
        ctx.beginPath();
        ctx.moveTo(tipX + Math.cos(perp) * tipHalf, tipY + Math.sin(perp) * tipHalf);
        ctx.lineTo(tipX - Math.cos(perp) * tipHalf, tipY - Math.sin(perp) * tipHalf);
        ctx.lineTo(bx - Math.cos(perp) * baseHalf, by - Math.sin(perp) * baseHalf);
        ctx.lineTo(bx + Math.cos(perp) * baseHalf, by + Math.sin(perp) * baseHalf);
        ctx.closePath();
        ctx.fill();
      }
    } else {
      // SMART MODEL
      const rArc = R - 4;
      const tickInk = isLightBg ? 'rgba(15, 23, 42, 0.28)' : 'rgba(226, 232, 240, 0.28)';
      const majInk = isLightBg ? 'rgba(15, 23, 42, 0.65)' : 'rgba(248, 250, 252, 0.72)';

      const zeroAng = -Math.PI / 2;
      const curAng = -Math.PI / 2 + (needleCent / 50) * halfAngle;
      if (!basicIdle) {
        ctx.beginPath();
        ctx.arc(cx, cy, rArc - 6, Math.min(zeroAng, curAng), Math.max(zeroAng, curAng));
        ctx.strokeStyle = isLocked ? pal.lock : (clampedCent < 0 ? pal.flat : pal.sharp);
        ctx.lineWidth = 8;
        ctx.lineCap = 'round';
        ctx.globalAlpha = 0.42;
        ctx.stroke();
        ctx.globalAlpha = 1;
      }

      for (let c = -50; c <= 50; c += 2.5) {
        const ang = -Math.PI / 2 + (c / 50) * halfAngle;
        const isZero = c === 0;
        const isMaj = (c % 10 === 0);
        const len = isZero ? 20 : (isMaj ? 13 : 6.5);
        ctx.beginPath();
        ctx.moveTo(cx + Math.cos(ang) * (rArc - len), cy + Math.sin(ang) * (rArc - len));
        ctx.lineTo(cx + Math.cos(ang) * rArc, cy + Math.sin(ang) * rArc);
        ctx.strokeStyle = isZero ? pal.lock : (isMaj ? majInk : tickInk);
        ctx.lineWidth = isZero ? 3 : (isMaj ? 1.8 : 1.1);
        ctx.stroke();
      }

      if (showBasicNeedle) {
        const nColor = basicIdle
          ? (isLightBg ? '#64748b' : '#94a3b8')
          : (isLocked ? pal.lock : (clampedCent < 0 ? pal.flat : pal.sharp));
        const needleLen = Math.max(24, Math.min(82, H * 0.35));
        ctx.strokeStyle = nColor;
        ctx.lineWidth = 3.6 + 1.55 * snapW;
        ctx.lineCap = 'round';
        ctx.beginPath();
        ctx.moveTo(cx + Math.cos(curAng) * (rArc - needleLen), cy + Math.sin(curAng) * (rArc - needleLen));
        ctx.lineTo(cx + Math.cos(curAng) * (rArc + 2), cy + Math.sin(curAng) * (rArc + 2));
        ctx.stroke();

        ctx.beginPath();
        ctx.arc(cx + Math.cos(curAng) * (rArc - needleLen), cy + Math.sin(curAng) * (rArc - needleLen), 4.5 + 1.0 * snapW, 0, Math.PI * 2);
        ctx.fillStyle = nColor;
        ctx.fill();
      }
    }

    // Center Note Readout (Dedicated Glass Mask Swap on Clip-LCD: English 1-Slot vs S-8 Solfège 2-Slot!)
    const noteCenterY = isLcd ? (H * 0.585) : (H * 0.615);
    const isLcdSolfege = (isLcd && state.basicNaming === 'solfege');
    const nonLcdSolRatio = (fp.name && fp.name.length >= 4)
      ? (state.basicShowStrNum ? 0.195 : 0.235)
      : (state.basicShowStrNum ? 0.22 : 0.26);
    const noteH = isLcdSolfege
      ? Math.max(24, Math.min(68, H * 0.292, W * (state.basicShowStrNum ? 0.195 : 0.225)))
      : (isLcd
        ? Math.max(26, Math.min(76, H * 0.305))
        : Math.max(26, Math.min(82, H * 0.325, state.basicNaming === 'solfege' ? W * nonLcdSolRatio : 999)));

    if (isLcd) {
      const onInk = '#111917';
      const ghostInk = 'rgba(17, 25, 23, 0.068)';
      const ghostSoft = 'rgba(17, 25, 23, 0.058)';

      if (isLcdSolfege) {
        const noteShiftX = state.basicShowStrNum ? (noteH * 0.04) : (noteH * 0.16);
        const m = drawRetroLcdSolfegeS8(ctx, cx - noteShiftX, noteCenterY, noteH, fp.name, onInk, ghostInk);

        if (state.basicShowStrNum) {
          const strDigit = strNum ? String(strNum) : null;
          drawBeveled7SegDigit(ctx, m.x0 - noteH * 0.36, noteCenterY + noteH * 0.17, noteH * 0.55, strDigit, onInk, ghostSoft, 7.5);
        }

        const ax = m.x1 + noteH * 0.11;
        drawLcdEngravedSharp(ctx, ax, m.y0 - noteH * 0.05, noteH * 0.36, m.isSharp, onInk, ghostInk, m.slantTan, noteCenterY);
        drawLcdMusicalCurvedFlat(ctx, ax + noteH * 0.29, m.y0 - noteH * 0.07, noteH * 0.44, m.isFlat, onInk, ghostInk, m.slantTan, noteCenterY);

        const octH = noteH * 0.45;
        const octCy = m.y1 + noteH * 0.08 - octH * 0.5;
        drawBeveled7SegDigit(ctx, ax + noteH * 0.24, octCy, octH, String(fp.octave), onInk, ghostSoft, 7.5);
      } else {
        const noteShiftX = state.basicShowStrNum ? (noteH * 0.06) : (noteH * 0.14);
        const m = drawRetroLcd14SegNote(ctx, cx - noteShiftX, noteCenterY, noteH, fp.name, onInk, ghostInk);

        if (state.basicShowStrNum) {
          const strDigit = strNum ? String(strNum) : null;
          drawBeveled7SegDigit(ctx, m.x0 - noteH * 0.36, noteCenterY + noteH * 0.18, noteH * 0.56, strDigit, onInk, ghostSoft, 7.5);
        }

        const ax = m.x1 + noteH * 0.13;
        drawLcdEngravedSharp(ctx, ax, m.y0 - noteH * 0.08, noteH * 0.38, m.isSharp, onInk, ghostInk, m.slantTan, noteCenterY);
        drawLcdMusicalCurvedFlat(ctx, ax + noteH * 0.30, m.y0 - noteH * 0.10, noteH * 0.47, m.isFlat, onInk, ghostInk, m.slantTan, noteCenterY);

        const octH = noteH * 0.46;
        const octCy = m.y1 + noteH * 0.11 - octH * 0.5;
        drawBeveled7SegDigit(ctx, ax + noteH * 0.25, octCy, octH, String(fp.octave), onInk, ghostSoft, 7.5);
      }

      // Fixed 3-Slot Etched Bottom Status Row (◀ FLAT | ● IN TUNE ● | SHARP ▶ — inactive stays as LCD ghost!)
      const barY = H - Math.max(11, H * 0.078);
      const ghostTxt = 'rgba(17, 25, 23, 0.125)';
      const isFlatNow = (!basicIdle && !isLocked && clampedCent < 0);
      const isSharpNow = (!basicIdle && !isLocked && clampedCent > 0);

      ctx.font = `900 ${Math.max(9.5, Math.min(12, Math.min(W * 0.032, H * 0.065))).toFixed(1)}px system-ui, sans-serif`;
      ctx.textBaseline = 'middle';
      ctx.textAlign = 'center';

      ctx.fillStyle = isFlatNow ? onInk : ghostTxt;
      ctx.fillText('◀ FLAT', W * 0.21, barY);

      ctx.fillStyle = (!basicIdle && isLocked) ? '#14532d' : ghostTxt;
      ctx.fillText('● IN TUNE ●', W * 0.50, barY);

      ctx.fillStyle = isSharpNow ? onInk : ghostTxt;
      ctx.fillText('SHARP ▶', W * 0.79, barY);
    } else {
      const mainInk = isOled ? (isLocked ? '#4ade80' : '#f8fafc') : (isLocked ? pal.lock : (isLightBg ? '#0f172a' : '#f8fafc'));
      const mainFont = `900 ${Math.floor(noteH)}px system-ui, -apple-system, sans-serif`;
      const octFont = `800 ${Math.floor(noteH * 0.38)}px ui-monospace, monospace`;
      ctx.font = mainFont;
      const nameW = ctx.measureText(fp.name).width;
      ctx.font = octFont;
      const octStr = String(fp.octave);
      const octW = ctx.measureText(octStr).width;
      const octGap = Math.max(2, noteH * 0.05);

      const showStrBadge = Boolean(state.basicShowStrNum && strNum);
      const badgeH = Math.max(18, Math.round(noteH * 0.42));
      const badgeW = Math.max(18, Math.round(badgeH * 0.88));
      const badgeGap = Math.max(5, Math.round(noteH * 0.13));

      const noteDrawX = showStrBadge
        ? (cx + (badgeW + badgeGap - octW - octGap) * 0.28)
        : (cx - (octW + octGap) * 0.34);

      if (showStrBadge) {
        const bx = noteDrawX - nameW * 0.5 - badgeGap - badgeW;
        const by = noteCenterY + noteH * 0.15 - badgeH * 0.5;
        ctx.beginPath();
        ctx.roundRect(bx, by, badgeW, badgeH, Math.max(4, badgeH * 0.24));
        ctx.fillStyle = isOled
          ? 'rgba(56, 189, 248, 0.14)'
          : (isLightBg ? 'rgba(2, 132, 199, 0.11)' : 'rgba(56, 189, 248, 0.14)');
        ctx.fill();
        ctx.strokeStyle = isOled
          ? 'rgba(56, 189, 248, 0.45)'
          : (isLightBg ? 'rgba(2, 132, 199, 0.42)' : 'rgba(56, 189, 248, 0.45)');
        ctx.lineWidth = 1.3;
        ctx.stroke();

        ctx.fillStyle = isOled ? '#7dd3fc' : (isLightBg ? '#0284c7' : '#7dd3fc');
        ctx.font = `850 ${Math.floor(badgeH * 0.64)}px ui-monospace, monospace`;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText(String(strNum), bx + badgeW * 0.5, by + badgeH * 0.52);
      }

      ctx.fillStyle = mainInk;
      ctx.font = mainFont;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(fp.name, noteDrawX, noteCenterY);

      // Always show octave number next to main note on Basic tuner display!
      ctx.fillStyle = isOled ? '#94a3b8' : (isLightBg ? '#475569' : '#94a3b8');
      ctx.font = octFont;
      ctx.textAlign = 'left';
      ctx.textBaseline = 'middle';
      ctx.fillText(octStr, noteDrawX + nameW * 0.5 + octGap, noteCenterY + noteH * 0.20);

      const badgeY = H - Math.max(11, H * 0.105);
      ctx.textAlign = 'center';
      if (basicIdle) {
        ctx.font = `800 ${Math.max(10, Math.min(12.5, H * 0.062)).toFixed(1)}px system-ui, sans-serif`;
        ctx.fillStyle = isLcd ? 'rgba(23, 33, 30, 0.55)' : (isLightBg && !isOled ? '#64748b' : '#94a3b8');
        ctx.fillText(t('canvasReady'), cx, badgeY);
      } else if (state.basicStrobe && !isLcd) {
        const bClean = Math.abs(state.displayCent) < 0.05 ? 0 : state.displayCent;
        const bSign = bClean > 0 ? '+' : '';
        ctx.font = `900 ${Math.max(11, Math.min(14, H * 0.070)).toFixed(1)}px ui-monospace, SFMono-Regular, Menlo, Consolas, monospace`;
        ctx.fillStyle = isLocked
          ? (isOled ? '#4ade80' : pal.lock)
          : (bClean < 0 ? (isOled ? '#38bdf8' : pal.flat) : (isOled ? '#fb923c' : pal.sharp));
        ctx.fillText(`${bSign}${bClean.toFixed(1)}¢`, cx, badgeY);
      } else {
        ctx.font = `800 ${Math.max(10, Math.min(12.5, H * 0.062)).toFixed(1)}px system-ui, sans-serif`;
        if (isLocked) {
          ctx.fillStyle = pal.lock;
          ctx.fillText(t('inTune'), cx, badgeY);
        } else if (clampedCent < 0) {
          ctx.fillStyle = pal.flat;
          ctx.fillText(t('flat'), cx, badgeY);
        } else {
          ctx.fillStyle = pal.sharp;
          ctx.fillText(t('sharp'), cx, badgeY);
        }
      }
    }
  }

  const PRO_BAR_LAMBDA_PX = [30, 22, 17, 13];

  function computeEffectiveProStrobeDeg() {
    return state.maxStrobeDeg;
  }

  function drawProNoteCluster(W, H, cx, cy, notePx, fp, strNum, centStr, isLocked, fgMain, fgSub, centCol, maxClusterW = Infinity) {
    ctx.save();
    let effNotePx = notePx;
    ctx.font = `900 ${Math.round(effNotePx)}px system-ui, -apple-system, sans-serif`;
    let nameW = ctx.measureText(fp.name).width;
    let octPx = Math.max(10.5, Math.round(effNotePx * 0.40));
    ctx.font = `800 ${octPx}px ui-monospace, monospace`;
    const octStr = String(fp.octave);
    let octW = ctx.measureText(octStr).width;

    let badgeW = strNum ? Math.max(17, Math.round(effNotePx * 0.43)) : 0;
    const gap = strNum ? 5.5 : 0;
    let totalW = badgeW + gap + nameW + octW;
    if (totalW > maxClusterW && maxClusterW > 36) {
      effNotePx = Math.max(15, effNotePx * (maxClusterW / totalW));
      ctx.font = `900 ${Math.round(effNotePx)}px system-ui, -apple-system, sans-serif`;
      nameW = ctx.measureText(fp.name).width;
      octPx = Math.max(9.5, Math.round(effNotePx * 0.40));
      ctx.font = `800 ${octPx}px ui-monospace, monospace`;
      octW = ctx.measureText(octStr).width;
      badgeW = strNum ? Math.max(15.5, Math.round(effNotePx * 0.43)) : 0;
      totalW = badgeW + gap + nameW + octW;
    }
    let startX = cx - totalW * 0.5;

    if (strNum) {
      const bh = Math.max(14.5, Math.round(effNotePx * 0.43));
      ctx.fillStyle = 'rgba(56, 189, 248, 0.16)';
      ctx.strokeStyle = 'rgba(56, 189, 248, 0.48)';
      ctx.lineWidth = 1.1;
      ctx.beginPath();
      ctx.roundRect(startX, cy - bh * 0.54, badgeW, bh, 4.5);
      ctx.fill();
      ctx.stroke();

      ctx.fillStyle = '#38bdf8';
      ctx.font = `850 ${Math.max(9, Math.round(bh * 0.60))}px ui-monospace, monospace`;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(String(strNum), startX + badgeW * 0.5, cy - bh * 0.02);
      startX += badgeW + gap;
    }

    ctx.fillStyle = isLocked ? '#22c55e' : fgMain;
    ctx.font = `900 ${Math.round(effNotePx)}px system-ui, -apple-system, sans-serif`;
    ctx.textAlign = 'left';
    ctx.textBaseline = 'middle';
    ctx.fillText(fp.name, startX, cy);

    ctx.fillStyle = fgSub;
    ctx.font = `800 ${octPx}px ui-monospace, monospace`;
    ctx.fillText(octStr, startX + nameW + 1.5, cy + effNotePx * 0.18);

    const centPx = Math.max(12, Math.round(notePx * 0.34));
    ctx.fillStyle = centCol;
    ctx.font = `900 ${centPx}px ui-monospace, monospace`;
    ctx.textAlign = 'center';
    ctx.fillText(centStr, cx, cy + notePx * 0.62);
    ctx.restore();
  }

  function drawProFourStageStrobeArc(W, H, fp, strNum, isLocked, info) {
    const isLightScreen = (state.screenTheme === 'paper' || state.screenTheme === 'lightcolor');
    const pal = THEMES[state.screenTheme] || THEMES.cyan;
    const bandColors = [pal.pri, pal.sec, pal.b3, pal.b4];
    const fgMain = isLightScreen ? '#0f172a' : '#f8fafc';
    const fgSub = isLightScreen ? '#475569' : '#94a3b8';
    const trackBg = state.screenTheme === 'lightcolor'
      ? 'rgba(15, 23, 42, 0.085)'
      : (state.screenTheme === 'paper' ? 'rgba(15, 23, 42, 0.10)' : 'rgba(255, 255, 255, 0.068)');

    const thetaDeg = computeEffectiveProStrobeDeg();
    const minDim = Math.min(W, H);
    const topHudPx = Math.max(11, Math.min(15, minDim * 0.038));
    const botLblPx = Math.max(9.2, Math.min(12.5, minDim * 0.029));
    const botHzPx = Math.max(13, Math.min(18.5, minDim * 0.045));
    const harmPx = Math.max(9.5, Math.min(13, minDim * 0.030));

    // 1. Clean Non-Overlapping Top HUD (angle degree removed; responsive legibility!)
    ctx.font = `800 ${topHudPx.toFixed(1)}px ui-monospace, monospace`;
    ctx.textAlign = 'left';
    ctx.textBaseline = 'top';
    const activeHarmIndices = state.proStrobeBands === '3oct' ? [0, 1, 3] : [0, 1, 2, 3];
    const bandCount = activeHarmIndices.length;
    const bandHudTag = state.proStrobeBands === '3oct' ? '1f·2f·4f' : '1f–4f';
    const profBadge = isExternalLineProfileActive() ? 'LINE' : 'MIC';
    const transActive = (info && info.strings.length === 0 && state.proTranspose !== 'C');
    const transLabel = state.proTranspose === 'Bb' ? 'B♭' : state.proTranspose === 'Eb' ? 'E♭' : state.proTranspose;
    const leftHudText = state.tunerMuted
      ? `${bandHudTag} · MUTED`
      : (transActive ? `${bandHudTag} · ${profBadge} · ${transLabel}` : `${bandHudTag} · ${profBadge}`);
    ctx.fillStyle = state.tunerMuted ? (isLightScreen ? '#e11d48' : '#fb7185') : fgSub;
    ctx.fillText(leftHudText, 12, 8.5);

    ctx.textAlign = 'right';
    ctx.fillStyle = fgSub;
    ctx.fillText(`A4 = ${state.proA4.toFixed(1)} Hz`, W - 12, 8.5);

    // 2. Bottom TARGET / DETECTED Hz (Responsive Font Scaling)
    const lockThresh = getProLockThresholdCents();
    const lockColorOn = lockThresh > 0;
    const proVisualLock = Boolean(isLocked && lockColorOn);
    const proIdle = (state.inputSource === 'mic' && state.nativeEngineRunning && !state.nativeSignalActive);
    const muteDim = state.tunerMuted ? 0.36 : 1.0;
    const getProBandAlpha = (k) => muteDim * (proVisualLock
      ? state.strobeLiveAlpha
      : Math.max(0.18, state.strobeLiveAlpha * (state.nativeBandAlpha[k] !== undefined ? state.nativeBandAlpha[k] : 1)));
    const fmtCent = formatProCentText(state.proReadoutCent);
    const centStr = proIdle ? '— —' : fmtCent.text;
    const centCol = proIdle
      ? fgSub
      : (lockColorOn
        ? (isLocked ? pal.lock : (fmtCent.clean < 0 ? pal.flat : pal.sharp))
        : pal.pri);

    const footY = H - 7;
    const lblOffset = Math.round(botHzPx + 1.5);
    ctx.textBaseline = 'bottom';
    ctx.textAlign = 'left';
    ctx.fillStyle = fgSub;
    ctx.font = `800 ${botLblPx.toFixed(1)}px system-ui, sans-serif`;
    ctx.fillText('TARGET', 12, footY - lblOffset);
    ctx.fillStyle = fgMain;
    ctx.font = `850 ${botHzPx.toFixed(1)}px ui-monospace, monospace`;
    ctx.fillText(`${state.targetFreq.toFixed(2)} Hz`, 12, footY);

    ctx.textAlign = 'right';
    ctx.fillStyle = fgSub;
    ctx.font = `800 ${botLblPx.toFixed(1)}px system-ui, sans-serif`;
    ctx.fillText('DETECTED', W - 12, footY - lblOffset);
    ctx.fillStyle = proIdle ? fgSub : (proVisualLock ? pal.lock : fgMain);
    ctx.font = `850 ${botHzPx.toFixed(1)}px ui-monospace, monospace`;
    ctx.fillText(proIdle ? '— — Hz' : `${state.detectedFreq.toFixed(2)} Hz`, W - 12, footY);

    // 3. S-5 Independent Top Horizontal Auxiliary Scale (+ Child M3/m3 Color Ticks)
    const auxActive = (state.proAuxScaleMode === 'linear' || state.proAuxScaleMode === 'zoom');
    const justTicksActive = Boolean(auxActive && state.justThirdMarks);
    if (auxActive) {
      const barY = Math.round(topHudPx + (justTicksActive ? 25 : 20));
      const bx0 = Math.max(24, Math.round(W * 0.095));
      const bx1 = W - bx0;
      const bw = Math.max(80, bx1 - bx0);
      const bMid = (bx0 + bx1) * 0.5;
      const isZoom = (state.proAuxScaleMode === 'zoom');

      // Horizontal baseline rail
      ctx.strokeStyle = isLightScreen ? 'rgba(15, 23, 42, 0.18)' : 'rgba(255, 255, 255, 0.16)';
      ctx.lineWidth = 1.4;
      ctx.beginPath();
      ctx.moveTo(bx0, barY);
      ctx.lineTo(bx1, barY);
      ctx.stroke();

      // -50c .. +50c ruler ticks
      for (let c = -50; c <= 50; c += 5) {
        if (isZoom && Math.abs(c) > 20 && (c % 10 !== 0)) continue;
        const x = bMid + mapProAuxCentFraction(c) * (bw * 0.5);
        const isZero = (c === 0);
        const isMaj = (c % 10 === 0) || (isZoom && Math.abs(c) === 5);
        const halfH = isZero ? 5.5 : (isMaj ? 3.5 : 1.9);
        ctx.strokeStyle = isZero ? fgMain : fgSub;
        ctx.globalAlpha = isZero ? 0.95 : (isMaj ? 0.65 : 0.34);
        ctx.lineWidth = isZero ? 2.1 : (isMaj ? 1.25 : 1.0);
        ctx.beginPath();
        ctx.moveTo(x, barY - halfH);
        ctx.lineTo(x, barY + halfH);
        ctx.stroke();
      }
      ctx.globalAlpha = 1;

      // Child Option: Pure Major 3rd (-13.7c) & Minor 3rd (+15.6c) COLOR TICKS (no triangles!)
      if (justTicksActive) {
        const m3Col = isLightScreen ? '#0284c7' : '#38bdf8';
        const min3Col = isLightScreen ? '#d97706' : '#fbbf24';
        [
          { cent: -13.7, tag: 'M3', col: m3Col },
          { cent: 15.6, tag: 'm3', col: min3Col }
        ].forEach(mk => {
          const jx = bMid + mapProAuxCentFraction(mk.cent) * (bw * 0.5);
          const hitJust = Math.abs(state.displayCent - mk.cent) <= 0.8;
          const tickCol = hitJust ? pal.lock : mk.col;
          ctx.strokeStyle = tickCol;
          ctx.lineWidth = 2.3;
          ctx.beginPath();
          ctx.moveTo(jx, barY - 6.2);
          ctx.lineTo(jx, barY + 5.2);
          ctx.stroke();

          ctx.fillStyle = tickCol;
          ctx.font = '850 8.5px ui-monospace, monospace';
          ctx.textAlign = 'center';
          ctx.textBaseline = 'bottom';
          ctx.fillText(mk.tag, jx, barY - 7.2);
        });
      }

      // Live Sliding Pointer below horizontal scale bar
      const px = bMid + mapProAuxCentFraction(state.displayCent) * (bw * 0.5);
      const ptrColor = proVisualLock ? pal.lock : (state.displayCent < 0 ? pal.flat : pal.sharp);
      ctx.fillStyle = ptrColor;
      ctx.beginPath();
      ctx.moveTo(px, barY + 1.2);
      ctx.lineTo(px - 4.4, barY + 8.6);
      ctx.lineTo(px + 4.4, barY + 8.6);
      ctx.closePath();
      ctx.fill();
    }

    // 4. Proportional Clearance for Top HUD, S-5 Aux Scale, Mute Pill, and Low-Hz Badge
    const lowBadgeVisible = (state.showLowHzWarn && !isExternalLineProfileActive() && state.targetFreq < 55.0);
    const auxExtraPad = auxActive ? (justTicksActive ? 28 : 23) : 0;
    const topPad = Math.round(topHudPx + auxExtraPad + 13);
    const botPad = lowBadgeVisible
      ? Math.round(botHzPx + botLblPx + 33)
      : Math.round(botHzPx + botLblPx + (thetaDeg >= 230 ? 7 : 14));
    const padX = 14;
    const boxW = Math.max(76, W - padX * 2);
    const boxH = Math.max(42, H - topPad - botPad);
    const cx = W * 0.5;

    if (boxH < 96 && thetaDeg <= 42) {
      const leftBayW = 98;
      drawProNoteCluster(W, H, padX + leftBayW * 0.48, topPad + boxH * 0.45, Math.min(25, boxH * 0.48), fp, strNum, centStr, proVisualLock, fgMain, fgSub, centCol, leftBayW - 6);

      const rx0 = padX + leftBayW + 6;
      const rw = Math.max(52, W - padX - rx0);
      const gap = 2.2;
      const bandH = Math.max(6, Math.min(18, (boxH - gap * (bandCount - 1) - 4) / bandCount));
      const totalB = bandH * bandCount + gap * (bandCount - 1);
      const ryTop = topPad + (boxH - totalB) * 0.5;
      const midX = rx0 + rw * 0.5;

      activeHarmIndices.forEach((k, slotIdx) => {
        const by = ryTop + slotIdx * (bandH + gap);
        ctx.fillStyle = trackBg;
        ctx.beginPath(); ctx.roundRect(rx0, by, rw, bandH, 3); ctx.fill();
        ctx.save(); ctx.beginPath(); ctx.roundRect(rx0, by, rw, bandH, 3); ctx.clip();
        ctx.globalAlpha = getProBandAlpha(k);
        const period = PRO_BAR_LAMBDA_PX[k];
        const off = ((state.scrollPx[k] % period) + period) % period;
        ctx.fillStyle = proVisualLock ? pal.lock : bandColors[k];
        const startX = midX + off - Math.ceil((midX - rx0 + period) / period) * period;
        for (let x = startX; x < rx0 + rw + period; x += period) {
          ctx.fillRect(x, by + 1, period * 0.50, bandH - 2);
        }
        ctx.restore();
      });
      return;
    }

    if (thetaDeg < 6) {
      const totalBand = Math.max(32, Math.min(146, boxH * 0.53));
      const gap = Math.max(2.8, Math.min(5.5, totalBand * 0.045));
      const bThick = (totalBand - gap * (bandCount - 1)) / bandCount;
      const trackX0 = padX + 17;
      const trackW = boxW - 19;
      const midX = trackX0 + trackW * 0.5;

      const noteSz = Math.max(22, Math.min(52, (boxH - totalBand) * 0.48));
      const clusterH = noteSz * 1.36;
      const groupGap = Math.max(8, Math.min(24, (boxH - totalBand - clusterH) * 0.36));
      const yStart = topPad + Math.max(2, (boxH - (totalBand + groupGap + clusterH)) * 0.45);
      const noteCy = yStart + totalBand + groupGap + noteSz * 0.45;

      activeHarmIndices.forEach((k, slotIdx) => {
        const y = yStart + slotIdx * (bThick + gap);
        ctx.fillStyle = trackBg;
        ctx.beginPath(); ctx.roundRect(trackX0, y, trackW, bThick, 4); ctx.fill();

        ctx.fillStyle = fgSub;
        ctx.font = `800 ${harmPx.toFixed(1)}px ui-monospace, monospace`;
        ctx.textAlign = 'left'; ctx.textBaseline = 'middle';
        ctx.fillText(`${k + 1}f`, padX, y + bThick * 0.5);

        ctx.save(); ctx.beginPath(); ctx.roundRect(trackX0, y, trackW, bThick, 4); ctx.clip();
        ctx.globalAlpha = getProBandAlpha(k);
        const period = PRO_BAR_LAMBDA_PX[k];
        const off = ((state.scrollPx[k] % period) + period) % period;
        ctx.fillStyle = proVisualLock ? pal.lock : bandColors[k];
        const startX = midX + off - Math.ceil((midX - trackX0 + period) / period) * period;
        for (let x = startX; x < trackX0 + trackW + period; x += period) {
          ctx.beginPath(); ctx.roundRect(x, y + 1.4, period * 0.50, Math.max(3, bThick - 2.8), 2.2); ctx.fill();
        }
        ctx.restore();
      });

      drawProNoteCluster(W, H, cx, noteCy, noteSz, fp, strNum, centStr, proVisualLock, fgMain, fgSub, centCol, boxW - 16);
      return;
    }

    const theta = (thetaDeg * Math.PI) / 180;
    const halfAng = theta * 0.5;
    const sinHalf = Math.sin(Math.min(Math.PI * 0.5, halfAng));
    const rMaxHoriz = (boxW * 0.465) / Math.max(0.04, sinHalf);
    const shallowBoost = Math.max(0, 1 - (thetaDeg / 180));

    let rOuter, totalBand;
    if (thetaDeg <= 180) {
      totalBand = Math.max(24, Math.min(132, boxH * (0.30 + 0.22 * shallowBoost)));
      const cosH = Math.cos(halfAng);
      const availSag = Math.max(10, boxH * 0.62 - totalBand * cosH);
      rOuter = Math.min(rMaxHoriz, availSag / Math.max(0.008, 1 - cosH));
      totalBand = Math.min(totalBand, rOuter * 0.68);
    } else {
      rOuter = Math.min(rMaxHoriz, (boxH * 0.92) / (1 - Math.cos(halfAng)));
      totalBand = Math.max(22, Math.min(72, Math.min(boxH * 0.36, rOuter * 0.44)));
    }

    const gap = Math.max(2.2, Math.min(4.2, totalBand * 0.04));
    const bThick = (totalBand - gap * (bandCount - 1)) / bandCount;
    const rInnerMost = rOuter - totalBand;
    const cosHalf = Math.cos(halfAng);
    const fanVisualHeight = (thetaDeg <= 180)
      ? Math.max(totalBand, rOuter * (1 - cosHalf) + totalBand * cosHalf)
      : rOuter * (1 - cosHalf);

    let crestY, noteCy, notePx;
    if (thetaDeg >= 185) {
      crestY = topPad + Math.max(2, (boxH - fanVisualHeight) * 0.46);
      noteCy = (crestY + rOuter) - rInnerMost * 0.06;
      notePx = Math.max(20, Math.min(50, rInnerMost * 0.72));
    } else {
      const blend = Math.max(0, (thetaDeg - 115) / 70);
      const remBelow = Math.max(38, boxH - fanVisualHeight);
      notePx = Math.max(22, Math.min(54, remBelow * 0.48 + blend * 7));
      const effG = fanVisualHeight * (1 - blend * 0.35) + notePx * 1.34 + 10;
      crestY = topPad + Math.max(3, (boxH - effG) * 0.42);
      const underCrestY = crestY + totalBand + Math.max(22, (topPad + boxH - (crestY + totalBand)) * 0.46);
      const domeCenterY = (crestY + rOuter) - rInnerMost * 0.14;
      noteCy = underCrestY * (1 - blend) + domeCenterY * blend;
    }

    const cy = crestY + rOuter;
    const aStart = -Math.PI * 0.5 - halfAng;
    const aEnd = -Math.PI * 0.5 + halfAng;
    const fullCircle = thetaDeg >= 356;

    activeHarmIndices.forEach((k, slotIdx) => {
      const rOut = rOuter - slotIdx * (bThick + gap);
      const rIn = rOut - bThick;
      const rMid = (rOut + rIn) * 0.5;

      ctx.beginPath();
      if (fullCircle) ctx.arc(cx, cy, rMid, 0, Math.PI * 2);
      else ctx.arc(cx, cy, rMid, aStart, aEnd);
      ctx.strokeStyle = trackBg;
      ctx.lineWidth = bThick;
      ctx.stroke();

      ctx.save();
      ctx.beginPath();
      if (fullCircle) {
        ctx.arc(cx, cy, rOut, 0, Math.PI * 2, false);
        ctx.arc(cx, cy, rIn, Math.PI * 2, 0, true);
      } else {
        ctx.arc(cx, cy, rOut, aStart, aEnd, false);
        ctx.arc(cx, cy, rIn, aEnd, aStart, true);
      }
      ctx.closePath();
      ctx.clip();

      const segCount = Math.max(8, Math.round((Math.PI * 2 * rMid) / PRO_BAR_LAMBDA_PX[k]));
      const segStep = (Math.PI * 2) / segCount;
      const ph = -Math.PI * 0.5 + ((state.scrollPx[k] / rMid) % segStep);
      const i0 = fullCircle ? 0 : (Math.floor((aStart - ph) / segStep) - 1);
      const i1 = fullCircle ? segCount - 1 : (Math.ceil((aEnd - ph) / segStep) + 1);

      ctx.globalAlpha = getProBandAlpha(k);
      ctx.strokeStyle = proVisualLock ? pal.lock : bandColors[k];
      ctx.lineWidth = Math.max(2, bThick - 1.4);
      for (let i = i0; i <= i1; i++) {
        const s0 = ph + i * segStep;
        ctx.beginPath();
        ctx.arc(cx, cy, rMid, s0, s0 + segStep * 0.50);
        ctx.stroke();
      }
      ctx.restore();

      if (!fullCircle && thetaDeg <= 280 && bThick >= 6.5) {
        const lx = cx + Math.cos(aStart) * rMid + Math.sin(aStart) * 10.5;
        const ly = cy + Math.sin(aStart) * rMid - Math.cos(aStart) * 10.5;
        if (lx > 14 && lx < W - 14 && ly > 18 && ly < topPad + boxH - 4) {
          ctx.fillStyle = fgSub;
          ctx.font = `800 ${harmPx.toFixed(1)}px ui-monospace, monospace`;
          ctx.textAlign = 'center';
          ctx.textBaseline = 'middle';
          ctx.fillText(`${k + 1}f`, lx, ly);
        }
      }
    });

    // Pure optical strobe: fixed 12-o'clock center triangles removed (S-5 handles scale & M3/m3 ticks)

    const domeMaxW = thetaDeg >= 185 ? Math.max(68, Math.min(boxW - 16, rInnerMost * 1.66)) : (boxW - 16);
    drawProNoteCluster(W, H, cx, noteCy, notePx, fp, strNum, centStr, proVisualLock, fgMain, fgSub, centCol, domeMaxW);
  }

  // Clean Conflict-Free POLY Screen:
  // Top-left: ONLY "POLY · NS", Bottom near string labels: "Tap a string label to lock MONO"
  function getPolyLanePadding(width) {
    return state.appMode === 'pro' ? Math.max(18, width * 0.06) : Math.max(22, width * 0.08);
  }

  function drawPolyLanes(W, H, info) {
    const isPaper = (state.appMode === 'pro' && (state.screenTheme === 'paper' || state.screenTheme === 'lightcolor')) || (state.appMode === 'basic' && state.basicModel === 'clip-lcd');
    const fg = isPaper ? '#0f172a' : '#f8fafc';
    const sub = isPaper ? '#475569' : '#94a3b8';
    const count = info.strings.length;
    if (!count) return;

    if (state.appMode === 'pro') {
      const polyTopPx = Math.max(11, Math.min(15, Math.min(W, H) * 0.038));
      ctx.textBaseline = 'top';
      ctx.font = `850 ${polyTopPx.toFixed(1)}px ui-monospace, monospace`;
      ctx.fillStyle = state.tunerMuted ? (isPaper ? '#e11d48' : '#fb7185') : (isPaper ? '#0284c7' : '#38bdf8');
      ctx.textAlign = 'left';
      const polyProfBadge = isExternalLineProfileActive() ? 'LINE' : 'MIC';
      const polyLeftTxt = state.tunerMuted
        ? `POLY · MUTED`
        : `${t('canvasPolyCount', { count })} · ${polyProfBadge}`;
      ctx.fillText(polyLeftTxt, 12, 8.5);

      ctx.fillStyle = sub;
      ctx.textAlign = 'right';
      ctx.fillText(`A4 = ${state.proA4.toFixed(1)} Hz`, W - 12, 8.5);

      const padX = getPolyLanePadding(W);
      const colW = (W - padX * 2) / count;
      const y0 = Math.round(polyTopPx + 18);
      const labelY = H - 25;
      const hintY = H - 9;
      const laneH = Math.max(40, labelY - y0 - 10);
      const rows = 15;
      const cellH = (laneH - 4) / rows;

      const polyPal = THEMES[state.screenTheme] || THEMES.cyan;
      const polyLockThresh = getProLockThresholdCents();
      const polyLockOn = polyLockThresh > 0;
      const useNativePoly = (state.inputSource === 'mic' && state.nativeEngineRunning);
      info.strings.forEach((s, i) => {
        const cx = padX + colW * (i + 0.5);
        const nStatus = useNativePoly ? (state.nativePolyStatus[i] || 'missing') : 'tracked';
        const cent = (i === state.selectedStrIdx && state.inputSource === 'sim')
          ? state.displayCent
          : (state.polyCents[i % state.polyCents.length] !== undefined ? state.polyCents[i % state.polyCents.length] : 0);
        const polyHyst = (state.inputSource === 'sim' || !polyLockOn) ? 0 : Math.min(0.35, polyLockThresh * 0.60);
        if (nStatus !== 'tracked' || !polyLockOn) {
          state.polyLockLatched[i] = false;
        } else if (Math.abs(cent) <= polyLockThresh) {
          state.polyLockLatched[i] = true;
        } else if (Math.abs(cent) > polyLockThresh + polyHyst) {
          state.polyLockLatched[i] = false;
        }
        const locked = (nStatus === 'tracked') && polyLockOn && Boolean(state.polyLockLatched[i]);
        const visualLocked = Boolean(locked);
        const shift = getStringSemitoneShift(info.presetKey, i);
        const fp = formatNote(s.midi + shift);

        const devRow = Math.round((-cent / 35) * ((rows - 1) / 2));
        const activeRow = Math.max(0, Math.min(rows - 1, Math.floor(rows / 2) + devRow));
        const barW = Math.max(5.5, Math.min(32, colW * 0.68));

        for (let r = 0; r < rows; r++) {
          const ry = y0 + 2 + r * cellH;
          const isCenter = (r === Math.floor(rows / 2));
          const isAmbig = (nStatus === 'ambiguous' && isCenter);
          const isLit = (nStatus === 'tracked' && ((r === activeRow) || (visualLocked && isCenter))) || isAmbig;
          ctx.fillStyle = isLit
            ? (isAmbig ? '#fbbf24' : (visualLocked ? '#22c55e' : (isCenter ? polyPal.pri : (r < rows / 2 ? '#fb7185' : '#38bdf8'))))
            : (isCenter
              ? (polyLockOn
                ? (isPaper ? 'rgba(22, 163, 74, 0.24)' : 'rgba(34, 197, 94, 0.20)')
                : (isPaper ? 'rgba(15, 23, 42, 0.14)' : 'rgba(255, 255, 255, 0.13)'))
              : (isPaper ? 'rgba(15, 23, 42, 0.08)' : 'rgba(255, 255, 255, 0.058)'));
          ctx.beginPath();
          ctx.roundRect(cx - barW * 0.5, ry + 0.7, barW, Math.max(2, cellH - 1.4), 2);
          ctx.fill();
        }

        ctx.fillStyle = visualLocked ? (isPaper ? '#15803d' : '#4ade80') : fg;
        ctx.font = '850 10.5px system-ui, sans-serif';
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText(`${s.num}${fp.name}`, cx, labelY, Math.max(16, colW - 3));
      });

      ctx.fillStyle = sub;
      ctx.font = '750 9.5px system-ui, sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(t('canvasProPolyHint'), W * 0.5, hintY);
      return;
    }

    // Basic Mode Poly Lanes (Smart Light/Dark + Clip-OLED + Clip-LCD)
    const isLcd = (state.basicModel === 'clip-lcd');
    const isLightSmart = (state.basicModel === 'smart' && (rootEl.dataset.background === 'light' || rootEl.dataset.background === 'mid-light'));
    const showStrNum = Boolean(state.basicShowStrNum);
    const showOct = Boolean(state.basicShowOctave);

    const padX = getPolyLanePadding(W);
    const colW = (W - padX * 2) / count;
    const barTop = 28;
    const compactH = H < 170;
    const footerH = showStrNum ? (compactH ? 38 : 44) : (compactH ? 23 : 27);
    const barBot = Math.max(barTop + 44, H - footerH);
    const lh = barBot - barTop;
    const midY = barTop + lh * 0.5;

    const hintColor = isLcd ? 'rgba(17, 25, 23, 0.72)' : (isLightSmart ? '#475569' : '#94a3b8');
    ctx.fillStyle = hintColor;
    ctx.font = '800 10.5px system-ui, sans-serif';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(t('canvasBasicPolyHint'), W * 0.5, 13);

    ctx.strokeStyle = isLcd ? 'rgba(20, 83, 45, 0.45)' : (isLightSmart ? 'rgba(22, 163, 74, 0.50)' : 'rgba(34, 197, 94, 0.42)');
    ctx.setLineDash([4, 4]);
    ctx.lineWidth = 1.5;
    ctx.beginPath(); ctx.moveTo(padX, midY); ctx.lineTo(W - padX, midY); ctx.stroke();
    ctx.setLineDash([]);

    const useNativeBasicPoly = (state.inputSource === 'mic' && state.nativeEngineRunning);
    info.strings.forEach((s, i) => {
      const x = padX + colW * (i + 0.5);
      const nStatus = useNativeBasicPoly ? (state.nativePolyStatus[i] || 'missing') : 'tracked';
      const cent = state.polyCents[i] !== undefined ? state.polyCents[i] : 0;
      const bPolyThresh = getBasicLockThresholdCents();
      const bPolyHyst = (state.inputSource === 'sim') ? 0 : 0.42;
      if (nStatus !== 'tracked') {
        state.polyLockLatched[i] = false;
      } else if (Math.abs(cent) <= bPolyThresh) {
        state.polyLockLatched[i] = true;
      } else if (Math.abs(cent) > bPolyThresh + bPolyHyst) {
        state.polyLockLatched[i] = false;
      }
      const ok = (nStatus === 'tracked') && Boolean(state.polyLockLatched[i]);
      const shift = getStringSemitoneShift(info.presetKey, i);
      const fp = formatNote(s.midi + shift);
      const lw = Math.min(42, colW * 0.66);

      ctx.fillStyle = isLcd
        ? 'rgba(17, 25, 23, 0.09)'
        : (isLightSmart ? 'rgba(30, 41, 59, 0.78)' : 'rgba(15, 23, 42, 0.74)');
      ctx.strokeStyle = isLcd
        ? (ok ? 'rgba(20, 83, 45, 0.68)' : 'rgba(17, 25, 23, 0.25)')
        : (ok ? 'rgba(34, 197, 94, 0.62)' : (isLightSmart ? 'rgba(15, 23, 42, 0.26)' : 'rgba(148, 163, 184, 0.24)'));
      ctx.lineWidth = 1.25;
      ctx.beginPath(); ctx.roundRect(x - lw * 0.5, barTop, lw, lh, 8); ctx.fill(); ctx.stroke();

      if (nStatus !== 'missing') {
        const norm = nStatus === 'ambiguous' ? 0 : Math.max(-1, Math.min(1, cent / 35));
        const py = midY - norm * (lh * 0.38);
        ctx.fillStyle = nStatus === 'ambiguous'
          ? '#fbbf24'
          : (isLcd
            ? (ok ? '#15803d' : '#141e1b')
            : (ok ? '#22c55e' : (cent > 0 ? '#fb7185' : '#38bdf8')));
        ctx.beginPath(); ctx.roundRect(x - lw * 0.4, py - 4.5, lw * 0.8, 9, 4); ctx.fill();
      }

      // Optional String Number Badge right below bar when String Number (basicShowStrNum) is ON
      let noteCy = barBot + footerH * 0.5 + 1;
      if (showStrNum && s.num) {
        const bH = compactH ? 13.5 : 15.5;
        const bW = Math.max(bH + 2, s.num >= 10 ? bH + 7 : bH + 2.5);
        const bx = x - bW * 0.5;
        const by = barBot + (compactH ? 4 : 5);
        ctx.beginPath();
        ctx.roundRect(bx, by, bW, bH, 4.5);
        ctx.fillStyle = isLcd
          ? 'rgba(17, 25, 23, 0.08)'
          : (isLightSmart ? 'rgba(2, 132, 199, 0.12)' : 'rgba(56, 189, 248, 0.15)');
        ctx.fill();
        ctx.strokeStyle = isLcd
          ? 'rgba(17, 25, 23, 0.35)'
          : (isLightSmart ? 'rgba(2, 132, 199, 0.42)' : 'rgba(56, 189, 248, 0.46)');
        ctx.lineWidth = 1.1;
        ctx.stroke();

        ctx.fillStyle = isLcd ? '#111917' : (isLightSmart ? '#0284c7' : '#7dd3fc');
        ctx.font = `850 ${(compactH ? 9.5 : 10.5).toFixed(1)}px ui-monospace, monospace`;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText(String(s.num), x, by + bH * 0.53);

        noteCy = by + bH + (compactH ? 10 : 12);
      }

      // Note Name (+ optional octave subscript if basicShowOctave is ON)
      const baseNotePx = compactH ? 12.2 : (fp.name.length >= 3 ? 12.2 : 13.5);
      const noteInk = isLcd
        ? (ok ? '#14532d' : '#111917')
        : (isLightSmart ? (ok ? '#15803d' : '#0f172a') : (ok ? '#4ade80' : '#f8fafc'));
      ctx.font = `850 ${baseNotePx.toFixed(1)}px system-ui, -apple-system, sans-serif`;
      ctx.textBaseline = 'middle';
      if (showOct) {
        const nameW = ctx.measureText(fp.name).width;
        const octFont = `800 ${(baseNotePx * 0.72).toFixed(1)}px ui-monospace, monospace`;
        ctx.font = octFont;
        const octStr = String(fp.octave);
        const octW = ctx.measureText(octStr).width;
        const totalW = nameW + 1 + octW;
        const startX = x - totalW * 0.5;

        ctx.fillStyle = noteInk;
        ctx.font = `850 ${baseNotePx.toFixed(1)}px system-ui, -apple-system, sans-serif`;
        ctx.textAlign = 'left';
        ctx.fillText(fp.name, startX, noteCy);

        ctx.fillStyle = isLcd ? 'rgba(17, 25, 23, 0.68)' : (isLightSmart ? '#475569' : '#94a3b8');
        ctx.font = octFont;
        ctx.fillText(octStr, startX + nameW + 1, noteCy + 2);
      } else {
        ctx.fillStyle = noteInk;
        ctx.textAlign = 'center';
        ctx.fillText(fp.name, x, noteCy, Math.max(18, colW - 3));
      }
    });
  }

  // ======================================================================
  // 11. UI Synchronization & Strictly Isolated Settings Dialogs
  // ======================================================================
  let toastT = null;
  function promoteToastTopLayer() {
    const el = document.getElementById('toastBanner');
    if (!el || el.classList.contains('hidden')) return;
    if (typeof el.showPopover === 'function') {
      if (el.parentNode !== document.body) document.body.appendChild(el);
      try {
        if (el.matches(':popover-open')) el.hidePopover();
        el.showPopover();
      } catch (e) {}
    } else {
      const openDlgs = document.querySelectorAll('dialog[open]');
      const host = openDlgs.length ? openDlgs[openDlgs.length - 1] : document.body;
      if (el.parentNode !== host) host.appendChild(el);
    }
  }
  function hideToastBanner() {
    const el = document.getElementById('toastBanner');
    if (!el) return;
    try {
      if (typeof el.hidePopover === 'function' && el.matches(':popover-open')) {
        el.hidePopover();
      }
    } catch (e) {}
    el.classList.add('hidden');
    if (el.parentNode !== document.body && !document.querySelector('dialog[open]')) {
      document.body.appendChild(el);
    }
  }
  function showToast(msg) {
    const el = document.getElementById('toastBanner');
    if (!el) return;
    el.textContent = msg;
    el.classList.remove('hidden');
    promoteToastTopLayer();
    clearTimeout(toastT);
    toastT = setTimeout(hideToastBanner, 2300);
  }
  if (typeof MutationObserver === 'function') {
    const dlgToastObs = new MutationObserver(() => {
      const el = document.getElementById('toastBanner');
      if (el && !el.classList.contains('hidden')) promoteToastTopLayer();
    });
    document.querySelectorAll('dialog').forEach(dlg => {
      dlgToastObs.observe(dlg, { attributes: true, attributeFilter: ['open'] });
    });
  }

  function syncUI() {
    enforceStateInvariants();

    rootEl.lang = state.lang;
    rootEl.dataset.mode = state.appMode;
    rootEl.dataset.basicModel = state.basicModel;
    rootEl.dataset.background = state.background;
    rootEl.dataset.body = state.bodyColor;
    rootEl.dataset.screen = state.screenTheme;
    rootEl.dataset.proAux = (state.proAuxScaleMode !== 'off') ? 'on' : 'off';

    mountCanvasIntoActiveHost();
    resolveMode();

    document.querySelectorAll('[data-i18n]').forEach(el => {
      const k = el.getAttribute('data-i18n');
      if (k) el.textContent = t(k);
    });
    document.querySelectorAll('[data-i18n-title]').forEach(el => {
      const k = el.getAttribute('data-i18n-title');
      if (k) el.title = t(k);
    });
    document.querySelectorAll('[data-i18n-aria]').forEach(el => {
      const k = el.getAttribute('data-i18n-aria');
      if (k) el.setAttribute('aria-label', t(k));
    });
    document.querySelectorAll('[data-i18n-placeholder]').forEach(el => {
      const k = el.getAttribute('data-i18n-placeholder');
      if (k) el.setAttribute('placeholder', t(k));
    });

    // External-only Basic / Pro switch
    document.querySelectorAll('[data-tier-switch]').forEach(btn => {
      const active = btn.dataset.tierSwitch === state.appMode;
      btn.className = 'capsule-item' + (active ? (state.appMode === 'pro' ? ' is-pro-active' : ' is-active') : '');
    });

    // Basic Corner Dock (Responsive HD-A / Compact LOD Vector Icon + Label + Popover)
    const bp = BASIC_PRESETS.find(p => p.id === state.basicPresetId) || BASIC_PRESETS[1];
    state.basicPresetId = bp.id;
    document.getElementById('basicPresetLabel').textContent = tPresetName(bp, 'name');
    document.querySelectorAll('[data-basic-preset]').forEach(btn => {
      const pid = btn.dataset.basicPreset;
      const pItem = BASIC_PRESETS.find(x => x.id === pid);
      btn.classList.toggle('is-selected', pid === state.basicPresetId);
      const iconSlot = btn.querySelector('[data-basic-pop-icon]');
      // 24px menu thumbnails use Compact Bold Stencil LOD for maximum crispness at small size
      if (iconSlot && !iconSlot.innerHTML) iconSlot.innerHTML = getBasicInstStencilSVG(pid, false);
      const lblSlot = btn.querySelector('[data-basic-pop-lbl]');
      if (lblSlot && pItem) lblSlot.textContent = tPresetName(pItem, 'pop') || tPresetName(pItem, 'name');
    });
    // Tune Mode & Contextual [MONO Only] Capsule (Basic + Pro) + Basic Bass [MONO Recommended] Badge
    const info = getActivePresetInfo();
    document.querySelectorAll('[data-tune-mode]').forEach(btn => {
      const m = btn.dataset.tuneMode;
      btn.disabled = (m === 'POLY' && !info.polyAllowed);
      btn.classList.toggle('is-active', state.tuneMode === m);
    });

    // Basic Mode: Only Chromatic is MONO-only; Bass shows MONO-recommended pill ONLY when not already in MONO (POLY / AUTO)
    const isBasicChr = (state.appMode === 'basic' && state.basicPresetId === 'basic_chromatic');
    document.getElementById('basicModeStrip').hidden = isBasicChr;
    document.getElementById('basicMonoOnlyBadge').hidden = !isBasicChr;
    document.getElementById('basicBassMonoHint').hidden = !(state.appMode === 'basic' && state.basicPresetId === 'basic_bass_4l' && state.tuneMode !== 'MONO');

    const wsLodEl = document.getElementById('basicWorkspace');
    if (wsLodEl) wsLodEl.dataset.lodSig = '';
    syncBasicResponsiveScale();

    // Pro Mode: Show [MONO | POLY] when 2..8 strings, otherwise show [MONO Only + reason]
    document.getElementById('proModeStrip').hidden = !info.polyAllowed;
    const proMonoWell = document.getElementById('proMonoOnlyWell');
    proMonoWell.hidden = info.polyAllowed;
    if (!info.polyAllowed) {
      const cnt = info.strings.length;
      document.getElementById('proMonoOnlyReason').textContent = cnt === 0
        ? t('btnChromatic')
        : (cnt === 1 ? t('monoReasonSingle') : t('monoReasonMulti', { count: cnt }));
    }

    // Pro Deck & Speaker Grille Indicator (Candidate D: [440 | 442 | 440.0Hz ⚙])
    const isA4_440 = Math.abs(state.proA4 - 440.0) < 0.04;
    const isA4_442 = Math.abs(state.proA4 - 442.0) < 0.04;
    const btnQ440 = document.getElementById('btnProA4Quick440');
    const btnQ442 = document.getElementById('btnProA4Quick442');
    const btnA4Open = document.getElementById('btnProA4Center');
    btnQ440.classList.toggle('is-active', isA4_440);
    btnQ440.setAttribute('aria-pressed', String(isA4_440));
    btnQ442.classList.toggle('is-active', isA4_442);
    btnQ442.setAttribute('aria-pressed', String(isA4_442));
    btnA4Open.classList.toggle('is-custom', !isA4_440 && !isA4_442);
    document.getElementById('lblProA4DeckVal').textContent = `${state.proA4.toFixed(1)}Hz…`;
    const proDroneBtn = document.getElementById('btnProDrone');
    proDroneBtn.classList.toggle('is-lit', state.droneOn);
    proDroneBtn.setAttribute('aria-pressed', String(Boolean(state.droneOn)));
    const dOffTxt = t('droneOff');
    const dOnTxt = t('droneOn');
    document.getElementById('proDroneLabel').textContent = state.droneOn ? dOnTxt : dOffTxt;
    document.getElementById('proDroneSizerText').textContent = state.droneOn ? dOffTxt : dOnTxt;

    const droneAudible = Boolean(state.droneOn && !state.tunerMuted && !state.muted && state.volume > 0);
    ['proGrilleLeft', 'proGrilleRight'].forEach(gid => {
      const gEl = document.getElementById(gid);
      if (gEl) gEl.classList.toggle('is-drone-lit', droneAudible);
    });
    const fsBtn = document.getElementById('btnProFootswitch');
    const fsLed = document.getElementById('proStompLed');
    const fsLbl = document.getElementById('proStompLabel');
    const fsWrap = document.getElementById('proStompStatusWrap');
    const scrMutePill = document.getElementById('proScreenMutePill');
    const hudMuteBtn = document.getElementById('btnProHudMuteToggle');
    if (fsBtn) fsBtn.setAttribute('aria-pressed', String(Boolean(state.tunerMuted)));
    if (hudMuteBtn) hudMuteBtn.setAttribute('aria-pressed', String(Boolean(state.tunerMuted)));
    if (fsLed) fsLed.classList.toggle('is-muted', Boolean(state.tunerMuted));
    if (fsWrap) fsWrap.classList.toggle('is-muted', Boolean(state.tunerMuted));
    if (fsLbl) fsLbl.textContent = state.tunerMuted ? 'MUTED' : 'TUNING';
    if (scrMutePill) scrMutePill.hidden = !(state.appMode === 'pro' && state.tunerMuted);

    // Test Bar (Hidden automatically in native Android app so UI runs 100% pure native)
    const isNativeHost = hasNativeTunerBridge();
    if (isNativeHost) state.showTestBar = false;
    document.getElementById('testSoundBar').hidden = isNativeHost || !state.showTestBar;
    const basicTestToggle = document.getElementById('chkBasicTestBar');
    const proTestToggle = document.getElementById('chkProTestBar');
    if (basicTestToggle) basicTestToggle.hidden = isNativeHost;
    if (proTestToggle) proTestToggle.hidden = isNativeHost;
    document.getElementById('btnSourceSim').classList.toggle('is-on', state.inputSource === 'sim');
    document.getElementById('btnSourceMic').classList.toggle('is-on', state.inputSource === 'mic');
    document.getElementById('btnSimStrum').disabled = !info.polyAllowed;
    const simSl = document.getElementById('sliderSimCent');
    const simOut = document.getElementById('simCentReadout');
    const effProPrec = getEffectiveProCentPrecision();
    const isProHundredth = (state.appMode === 'pro' && effProPrec === '0.01');
    const isProIntCent = (state.appMode === 'pro' && effProPrec === '1');
    simSl.step = isProHundredth ? '0.01' : (isProIntCent ? '1' : '0.1');
    simSl.value = String(state.simCent);
    simOut.style.width = isProHundredth ? '6.2ch' : '5.2ch';
    const simDigits = isProHundredth ? 2 : (isProIntCent ? 0 : 1);
    const simEps = isProHundredth ? 0.005 : (isProIntCent ? 0.5 : 0.05);
    const simClean = Math.abs(state.simCent) < simEps ? 0 : state.simCent;
    simOut.textContent = `${simClean > 0 ? '+' : ''}${simClean.toFixed(simDigits)}¢`;

    // --- BASIC SETTINGS DIALOG ---
    document.querySelectorAll('[data-basic-model-btn]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.basicModelBtn === state.basicModel));
    });
    document.querySelectorAll('[data-basic-naming-btn]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.basicNamingBtn === state.basicNaming));
    });
    document.querySelectorAll('[data-basic-tol-btn]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.basicTolBtn === state.basicLockPrecision));
    });
    document.querySelectorAll('[data-basic-acc]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.basicAcc === state.basicAccMode));
    });
    const effBasicStrobe = state.basicStrobe && state.basicModel !== 'clip-lcd';
    document.getElementById('basicAdvActiveDot').hidden = (state.basicNaming === 'english' && state.basicAccMode === 'auto' && state.basicLockPrecision === 'normal' && !effBasicStrobe && !state.showTestBar);
    const basicSoHint = document.getElementById('basicLcdSoHint');
    if (basicSoHint) basicSoHint.hidden = (state.basicNaming !== 'solfege');
    const basicPrevStrip = document.getElementById('basicScalePreviewStrip');
    if (basicPrevStrip) {
      const nextBasicScaleSig = `${state.lang}|${state.basicNaming}|${state.basicAccMode}`;
      if (nextBasicScaleSig !== lastBasicScaleSig) {
        lastBasicScaleSig = nextBasicScaleSig;
        const bBlacks = new Set([1, 3, 6, 8, 10]);
        basicPrevStrip.innerHTML = Array.from({ length: 12 }, (_, pc) => {
          const n = formatNote(60 + pc, '', 'basic').name;
          return `<span class="scale-chip ${bBlacks.has(pc) ? 'is-acc' : ''}">${n}</span>`;
        }).join('');
      }
    }
    const chkBasicStrobe = document.getElementById('chkBasicStrobe');
    const isClipLcd = state.basicModel === 'clip-lcd';
    chkBasicStrobe.disabled = isClipLcd;
    chkBasicStrobe.setAttribute('aria-pressed', String(state.basicStrobe && !isClipLcd));
    document.getElementById('lblBasicStrobeText').textContent = isClipLcd ? t('lblStrobeLcdDisabled') : t('lblStrobeMode');

    document.getElementById('chkBasicNeedleSnap').setAttribute('aria-pressed', String(Boolean(state.basicNeedleSnap)));
    document.getElementById('chkBasicIdleNeedle').setAttribute('aria-pressed', String(Boolean(state.basicIdleNeedle)));
    document.getElementById('chkBasicGreenStr').setAttribute('aria-pressed', String(Boolean(state.basicGreenString)));
    document.getElementById('chkBasicStrNum').setAttribute('aria-pressed', String(state.basicShowStrNum));
    document.getElementById('chkBasicOctave').setAttribute('aria-pressed', String(state.basicShowOctave));
    document.getElementById('chkBasicClick').setAttribute('aria-pressed', String(state.clickSound));
    document.getElementById('chkBasicTestBar').setAttribute('aria-pressed', String(state.showTestBar));

    const effVol = getEffectiveVolume();
    const isMutedNow = state.muted || state.volume <= 0;
    [
      { well: 'basicVolWell', muteBtn: 'btnBasicMute', slider: 'sliderBasicVol', out: 'basicVolReadout' },
      { well: 'proVolWell', muteBtn: 'btnProMute', slider: 'sliderProVol', out: 'proVolReadout' },
      { well: 'proDeckVolWell', muteBtn: 'btnProDeckMute', slider: 'sliderProDeckVol', out: 'proDeckVolReadout' }
    ].forEach(cfg => {
      const wellEl = document.getElementById(cfg.well);
      const mBtn = document.getElementById(cfg.muteBtn);
      const slEl = document.getElementById(cfg.slider);
      const outEl = document.getElementById(cfg.out);
      wellEl.classList.toggle('is-muted', isMutedNow);
      mBtn.classList.toggle('is-muted', isMutedNow);
      mBtn.setAttribute('aria-pressed', String(isMutedNow));
      mBtn.querySelector('.ico-vol-on').classList.toggle('hidden', isMutedNow);
      mBtn.querySelector('.ico-vol-off').classList.toggle('hidden', !isMutedNow);
      slEl.value = String(effVol);
      slEl.style.setProperty('--vol-pct', `${effVol}%`);
      outEl.textContent = `${effVol}%`;
    });

    // --- PRO SETTINGS DIALOG ---
    const isLineActive = isExternalLineProfileActive();
    document.getElementById('chkProStompBay').setAttribute('aria-pressed', String(state.showStompBay));
    document.getElementById('chkProGreenStr').setAttribute('aria-pressed', String(Boolean(state.proGreenString)));
    document.getElementById('chkProClick').setAttribute('aria-pressed', String(state.clickSound));
    document.getElementById('chkProTestBar').setAttribute('aria-pressed', String(state.showTestBar));
    document.getElementById('chkProCFMarkers').setAttribute('aria-pressed', String(state.showCFMarkers));
    document.getElementById('chkProLowHzWarn').setAttribute('aria-pressed', String(state.showLowHzWarn));
    document.querySelectorAll('[data-cent-prec]').forEach(b => {
      const p = b.dataset.centPrec;
      const lockedOnMic = (p === '0.01' && !isLineActive);
      b.disabled = lockedOnMic;
      b.title = lockedOnMic ? t('tipCentPrecMicLocked') : '';
      b.setAttribute('aria-pressed', String(p === effProPrec));
    });

    const angSl = document.getElementById('sliderProStrobeAngle');
    if (document.activeElement !== angSl) angSl.value = String(state.maxStrobeDeg);
    document.getElementById('lblProAngleVal').textContent = `${state.maxStrobeDeg}°`;

    const lockSl = document.getElementById('sliderProLockRange');
    if (document.activeElement !== lockSl) lockSl.value = String(state.proLockRangeIdx);
    document.getElementById('lblProLockRangeVal').textContent = formatProLockRangeLabel();

    const pMaxSl = document.getElementById('sliderProPedalMaxH');
    if (document.activeElement !== pMaxSl) pMaxSl.value = String(state.proPedalMaxH);
    document.getElementById('lblProPedalMaxVal').textContent = state.proPedalMaxH >= 920
      ? t('valFit')
      : `${state.proPedalMaxH}px`;

    const sRatSl = document.getElementById('sliderProScrRatio');
    if (document.activeElement !== sRatSl) sRatSl.value = state.proScreenRatio.toFixed(2);
    document.getElementById('lblProScrRatioVal').textContent = state.proScreenRatio >= 1.45
      ? t('valMax')
      : `${Math.round(state.proScreenRatio * 100)}%`;

    document.querySelectorAll('[data-str-order]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.strOrder === state.stringOrder));
    });
    document.querySelectorAll('[data-strobe-bands]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.strobeBands === state.proStrobeBands));
    });
    document.querySelectorAll('[data-add-dir]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.addDir === state.addDirection));
    });



    document.querySelectorAll('[data-bg-btn]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.bgBtn === state.background)));
    document.querySelectorAll('[data-scr-btn]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.scrBtn === state.screenTheme)));
    document.querySelectorAll('[data-body-btn]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.bodyBtn === state.bodyColor)));

    const allProInsts = getAllProInstruments();
    const curAdvInst = allProInsts.find(i => i.id === state.proInstId);
    const curAdvTu = curAdvInst && curAdvInst.tunings
      ? (curAdvInst.tunings.find(x => x.id === state.proTuningId) || curAdvInst.tunings[0])
      : null;
    const defaultCF = Boolean((curAdvTu && curAdvTu.cfMarkers) || (curAdvInst && curAdvInst.cfMarkers));
    const hasAdvCustom = Math.abs(state.proA4 - 440.0) >= 0.05
      || state.naming !== 'english'
      || state.accMode !== 'auto'
      || state.whiteMode !== 'off'
      || state.proTranspose !== 'C'
      || state.proAuxScaleMode !== 'off'
      || state.justThirdMarks
      || state.inputProfile !== 'mic'
      || state.noiseGateDb !== -66
      || !state.showLowHzWarn
      || state.showTestBar
      || (state.showCFMarkers !== defaultCF);
    document.getElementById('proAdvActiveDot').hidden = !hasAdvCustom;

    document.querySelectorAll('[data-pro-adv-tab]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.proAdvTab === state.proAdvTab));
    });

    document.querySelectorAll('[data-transpose]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.transpose === state.proTranspose));
    });
    document.querySelectorAll('[data-aux-scale]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.auxScale === state.proAuxScaleMode));
    });
    const chkJustEl = document.getElementById('chkJustThirds');
    const auxIsOn = (state.proAuxScaleMode !== 'off');
    chkJustEl.disabled = !auxIsOn;
    chkJustEl.setAttribute('aria-pressed', String(auxIsOn && state.justThirdMarks));

    // Pro Notation Subview + Option A (Default disables BOTH E#/B# and Fb/Cb)
    document.querySelectorAll('[data-naming]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.naming === state.naming)));
    const accBtnAuto = document.querySelector('[data-acc="auto"]');
    const accBtnSharp = document.querySelector('[data-acc="sharp"]');
    const accBtnFlat = document.querySelector('[data-acc="flat"]');
    const wBtnOff = document.querySelector('[data-white="off"]');
    const wBtnSharp = document.getElementById('btnWhiteSharp');
    const wBtnFlat = document.getElementById('btnWhiteFlat');
    if (state.naming === 'german') {
      if (accBtnAuto) accBtnAuto.textContent = t('optAccGerAuto');
      if (accBtnSharp) accBtnSharp.textContent = t('optAccGerSharp');
      if (accBtnFlat) accBtnFlat.textContent = t('optAccGerFlat');
      if (wBtnOff) wBtnOff.textContent = t('optWhiteGerOff');
      if (wBtnSharp) wBtnSharp.textContent = 'F→Eis · C→His';
      if (wBtnFlat) wBtnFlat.textContent = 'E→Fes · H→Ces';
    } else if (state.naming === 'solfege') {
      if (accBtnAuto) accBtnAuto.textContent = t('optAccSolAuto');
      if (accBtnSharp) accBtnSharp.textContent = t('optAccSharp');
      if (accBtnFlat) accBtnFlat.textContent = t('optAccFlat');
      if (wBtnOff) wBtnOff.textContent = t('optWhiteSolOff');
      if (wBtnSharp) wBtnSharp.textContent = 'Fa→Mi♯ · Do→Si♯';
      if (wBtnFlat) wBtnFlat.textContent = 'Mi→Fa♭ · Si→Do♭';
    } else {
      if (accBtnAuto) accBtnAuto.textContent = t('optAccAuto');
      if (accBtnSharp) accBtnSharp.textContent = t('optAccSharp');
      if (accBtnFlat) accBtnFlat.textContent = t('optAccFlat');
      if (wBtnOff) wBtnOff.textContent = t('optWhiteOff');
      if (wBtnSharp) wBtnSharp.textContent = 'F→E♯ · C→B♯';
      if (wBtnFlat) wBtnFlat.textContent = 'E→F♭ · B→C♭';
    }
    document.querySelectorAll('[data-acc]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.acc === state.accMode)));
    wBtnSharp.disabled = (state.accMode !== 'sharp');
    wBtnFlat.disabled = (state.accMode !== 'flat');
    document.querySelectorAll('[data-white]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.white === state.whiteMode)));

    const prevStrip = document.getElementById('scalePreviewStrip');
    const nextProScaleSig = `${state.lang}|${state.naming}|${state.accMode}|${state.whiteMode}`;
    if (nextProScaleSig !== lastProScaleSig) {
      lastProScaleSig = nextProScaleSig;
      const blacks = new Set([1, 3, 6, 8, 10]);
      prevStrip.innerHTML = Array.from({ length: 12 }, (_, pc) => {
        const n = formatNote(60 + pc, '', 'pro').name;
        return `<span class="scale-chip ${blacks.has(pc) ? 'is-acc' : ''}">${n}</span>`;
      }).join('');
    }

    // Pro DSP Subview (Coarse 1Hz + Fine 0.0~0.9Hz + Direct Input)
    const roundedTenth = Math.round(state.proA4 * 10);
    const coarseInt = Math.floor(roundedTenth / 10);
    const fineDigit = roundedTenth % 10;

    const dirInput = document.getElementById('inputProA4Direct');
    if (document.activeElement !== dirInput) {
      dirInput.value = state.proA4.toFixed(1);
    }
    document.getElementById('dlgA4Readout').textContent = 'Hz';
    document.getElementById('sliderProA4').value = String(coarseInt);
    document.getElementById('lblA4CoarseVal').textContent = `${coarseInt} Hz`;

    const effFineDigit = (coarseInt >= 490 ? 0 : fineDigit);
    const fineSlider = document.getElementById('sliderProA4Fine');
    fineSlider.disabled = (coarseInt >= 490);
    fineSlider.value = String(effFineDigit);
    document.getElementById('lblA4FineVal').textContent = `.${effFineDigit} Hz`;
    document.querySelectorAll('#a4FineTicks [data-fine-tick]').forEach(sp => {
      sp.classList.toggle('is-cur', Number(sp.dataset.fineTick) === effFineDigit);
    });
    document.querySelectorAll('#a4CoarseTicks [data-coarse-tick]').forEach(sp => {
      sp.classList.toggle('is-cur', Number(sp.dataset.coarseTick) === coarseInt);
    });

    document.querySelectorAll('[data-a4-preset]').forEach(b => {
      b.setAttribute('aria-pressed', String(Math.abs(parseFloat(b.dataset.a4Preset) - state.proA4) < 0.06));
    });
    document.querySelectorAll('[data-audio-route]').forEach(b => {
      const r = b.dataset.audioRoute;
      const isExtBtn = (r === 'external');
      b.disabled = (isExtBtn && !state.externalInputConnected);
      const activeRoute = (state.externalInputConnected && state.audioInputRoute === 'external') ? 'external' : 'builtin';
      b.setAttribute('aria-pressed', String(r === activeRoute));
    });
    const nsTip = isLineActive ? t('tipNoiseSuppLineOff') : t('tipNoiseSupp');
    document.querySelectorAll('[data-noise-supp-row]').forEach(el => {
      el.title = nsTip;
      el.classList.toggle('is-disabled-row', isLineActive);
    });
    document.querySelectorAll('[data-noise-supp]').forEach(b => {
      b.disabled = isLineActive;
      b.setAttribute('aria-pressed', String(!isLineActive && b.dataset.noiseSupp === state.noiseSuppression));
    });
    document.querySelectorAll('[data-input-prof]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.inputProf === state.inputProfile)));
    document.getElementById('dlgNoiseVal').textContent = `${state.noiseGateDb} dB`;
    document.getElementById('sliderNoiseGate').value = String(state.noiseGateDb);

    const helpTip = t('btnHelp');
    ['btnBasicExtHelp', 'btnProExtHelp'].forEach(id => {
      const el = document.getElementById(id);
      if (el) { el.title = helpTip; el.setAttribute('aria-label', helpTip); }
    });
    const aboutTip = t('tipAboutApp');
    ['btnBasicExtAbout', 'btnProExtAbout'].forEach(id => {
      const el = document.getElementById(id);
      if (el) { el.title = aboutTip; el.setAttribute('aria-label', aboutTip); }
    });

    renderHeadstockOrProStrings();
    syncTopBarCompactFit();
    syncNativeBridgeAll();
    canvasDirty = true;
    scheduleSaveState();
  }

  function syncTopBarCompactFit() {
    const bBar = document.querySelector('.basic-topbar');
    if (bBar && bBar.clientWidth > 0) {
      const bBtns = [document.getElementById('btnBasicExtLang'), document.getElementById('btnBasicExtHelp')];
      bBtns.forEach(b => b && b.removeAttribute('data-compact'));
      if (bBar.scrollWidth > bBar.clientWidth + 1) {
        bBtns.forEach(b => b && b.setAttribute('data-compact', 'true'));
      }
    }
    const pBar = document.querySelector('.pedal-top-silk');
    if (pBar && pBar.clientWidth > 0) {
      const pBtns = [document.getElementById('btnProExtLang'), document.getElementById('btnProExtHelp')];
      pBtns.forEach(b => b && b.removeAttribute('data-compact'));
      if (pBar.scrollWidth > pBar.clientWidth + 1) {
        pBtns.forEach(b => b && b.setAttribute('data-compact', 'true'));
      }
    }
  }
  window.addEventListener('resize', syncTopBarCompactFit, { passive: true });

  // ======================================================================
  // 12. Shared Info Subview Builder (Lang / Help / About) for Basic & Pro Dialogs
  // ======================================================================
  function renderUnifiedHelpContent(hostEl) {
    hostEl.innerHTML = t('helpBodyHtml');
  }

  const basicDlg = document.getElementById('basicSettingsDialog');
  const proDlg = document.getElementById('proSettingsDialog');

  function showBasicSettingsView(v) {
    const nextV = (v === 'advanced') ? 'advanced' : 'main';
    state.basicSubView = nextV;
    const isMain = (nextV === 'main');
    const isAdv = (nextV === 'advanced');

    basicDlg.dataset.subview = nextV;
    document.getElementById('basicSetMain').hidden = !isMain;
    document.getElementById('basicSetAdvanced').hidden = !isAdv;
    const sub = document.getElementById('basicSetSub');
    if (sub) sub.hidden = true;

    document.getElementById('btnBasicSetBack').hidden = isMain;
    document.getElementById('btnBasicOpenAdvanced').hidden = !isMain;
    document.getElementById('btnResetBasic').hidden = !isMain;

    document.getElementById('basicSettingsTitle').textContent = isAdv
      ? t('dlgTitleAdvSettings')
      : t('dlgTitleSettings');
  }

  function setProAdvTab(tab) {
    state.proAdvTab = ['dsp', 'notation', 'wind'].includes(tab) ? tab : 'dsp';
    document.getElementById('proSetDsp').hidden = (state.proAdvTab !== 'dsp');
    document.getElementById('proSetNotation').hidden = (state.proAdvTab !== 'notation');
    document.getElementById('proSetWind').hidden = (state.proAdvTab !== 'wind');
    document.querySelectorAll('[data-pro-adv-tab]').forEach(b => {
      b.setAttribute('aria-pressed', String(b.dataset.proAdvTab === state.proAdvTab));
    });
  }

  function showProSettingsView(v) {
    if (['dsp', 'notation', 'wind'].includes(v)) {
      setProAdvTab(v);
      v = 'advanced';
    }
    const nextV = (v === 'advanced') ? 'advanced' : 'main';
    state.proSubView = nextV;
    const isMain = (nextV === 'main');
    const isAdv = (nextV === 'advanced');

    proDlg.dataset.subview = nextV;
    document.getElementById('proSetMain').hidden = !isMain;
    document.getElementById('proAdvWorkspace').hidden = !isAdv;
    document.getElementById('proAdvTabs').hidden = !isAdv;
    document.getElementById('proSetAdvanced').hidden = !isAdv;
    if (isAdv) setProAdvTab(state.proAdvTab);

    const sub = document.getElementById('proSetSub');
    if (sub) sub.hidden = true;

    document.getElementById('btnProSetBack').hidden = isMain;
    document.getElementById('btnProOpenAdvanced').hidden = !isMain;
    document.getElementById('btnResetPro').hidden = !isMain;

    document.getElementById('proSettingsTitle').textContent = isAdv
      ? t('dlgTitleAdvSettings')
      : t('dlgTitleSettings');
  }

  // ======================================================================
  // 13. Pro Preset Browser & Custom Builder
  // ======================================================================
  const proPresetDialog = document.getElementById('proPresetDialog');

  function clearAllProModOverrides() {
    const curInfo = getActivePresetInfo();
    resetPresetSemitoneShifts(curInfo.presetKey, 50);
    if (curInfo.baseTuningId) resetPresetSemitoneShifts(curInfo.baseTuningId, 50);
    resetPresetSemitoneShifts('pro_live_custom', 50);
    state.liveCustomActive = false;
    state.liveCustomStrings = [];
    state.liveLowExtCount = 0;
    state.liveHighExtCount = 0;
    state.liveRemovedLow = [];
    state.liveRemovedHigh = [];
  }

  function applyProSelection(inst, tu) {
    if (!inst || !tu) return;
    clearAllProModOverrides();
    state.dlgBrowseCat = inst.cat;
    state.dlgDraftCat = inst.cat;
    state.dlgDraftInstId = inst.id;
    state.dlgDraftTuningId = tu.id;
    state.proCategory = inst.cat;
    state.proInstId = inst.id;
    state.proTuningId = tu.id;
    if (!state.proCatMemory || typeof state.proCatMemory !== 'object') {
      state.proCatMemory = {};
    }
    state.proCatMemory[inst.cat] = { instId: inst.id, tuningId: tu.id };
    if (inst.id !== 'pro_chromatic' && !inst.isFreeCustom) {
      state.lastProPreset = { cat: inst.cat, instId: inst.id, tuningId: tu.id };
    }
    syncNotationFromProTuning(tu, inst);
    state.autoString = true;
    state.selectedStrIdx = 0;
    recalcPitch();
    syncUI();
  }

  function copyCustomJsonById(targetId) {
    const cp = state.customPresets.find(c => c.id === targetId);
    if (!cp) return;
    const txt = JSON.stringify({ name: cp.name, notation: encodeNotationCode(cp.notation), strings: cp.strings });
    const msg = t('toastJsonCopied');
    const fb = () => {
      const openDlgs = document.querySelectorAll('dialog[open]');
      const host = openDlgs.length ? openDlgs[openDlgs.length - 1] : document.body;
      const ta = document.createElement('textarea');
      ta.value = txt;
      ta.setAttribute('readonly', '');
      ta.style.cssText = 'position:fixed;left:-9999px;top:0;opacity:0;pointer-events:none;';
      host.appendChild(ta);
      ta.select();
      try { document.execCommand('copy'); } catch (e) {}
      host.removeChild(ta);
      showToast(msg);
    };
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(txt).then(() => showToast(msg), fb);
    } else fb();
  }

  function executeDeleteCustomById(targetId) {
    const idx = state.customPresets.findIndex(c => c.id === targetId);
    if (idx < 0) return;
    const targetObj = state.customPresets[idx];
    const dispName = tPresetName(targetObj, 'name') || targetObj.name || 'Custom';
    const deletedWasCommitted = (state.proInstId === targetId);
    const deletedWasDraft = (state.dlgDraftInstId === targetId);
    state.customPresets.splice(idx, 1);
    try { window.localStorage.setItem(CUSTOM_KEY, JSON.stringify(state.customPresets)); } catch (e) {}

    const all = getAllProInstruments();
    const remainingCustoms = all.filter(i => i.cat === 'custom');

    if (deletedWasCommitted) {
      const fallback = remainingCustoms[0] || PRO_INSTRUMENTS.find(i => i.id === 'gtr6') || PRO_INSTRUMENTS[0];
      applyProSelection(fallback, fallback.tunings[0]);
    }
    if (deletedWasDraft) {
      const draftFb = remainingCustoms[0] || all.find(i => i.id === state.proInstId) || PRO_INSTRUMENTS[1];
      state.dlgDraftCat = draftFb.cat;
      state.dlgDraftInstId = draftFb.id;
      state.dlgDraftTuningId = draftFb.tunings[0].id;
    }
    state.dlgBrowseCat = 'custom';
    renderProPresetDialog();
    showToast(t('toastDeletedCustom', { name: dispName }));
  }

  function deleteCustomById(targetId) {
    const idx = state.customPresets.findIndex(c => c.id === targetId);
    if (idx < 0) return;
    playClick();
    const all = getAllProInstruments();
    const inst = all.find(i => i.id === targetId) || state.customPresets[idx];
    const dispName = tPresetName(inst, 'name') || inst.name || 'Custom';
    openConfirmActionDialog({
      title: t('dlgConfirmDelCustomTitle'),
      message: t('dlgConfirmDelCustomMsg', { name: dispName }),
      confirmLabel: t('btnConfirmDeleteAction'),
      onConfirm: () => executeDeleteCustomById(targetId)
    });
  }

  function stripSummaryParen(txt) {
    const s = String(txt || '');
    const cleaned = s.replace(/\s*\([^)]*\)/g, '').trim();
    return cleaned || s;
  }

  let lastRenderedBrowseCat = null;

  function renderProPresetDialog() {
    const rightPane = document.getElementById('proPresetRightPane');
    const prevScrollTop = rightPane ? rightPane.scrollTop : 0;
    const all = getAllProInstruments();
    const customCnt = state.customPresets.length;
    document.getElementById('proCatCustomLbl').textContent = `${t('catCustom')}(${customCnt})`;
    document.getElementById('proCustomCountLabel').textContent = t('lblSavedCustomsCount', { count: customCnt });

    let draftInst = all.find(i => i.id === state.dlgDraftInstId) || all.find(i => i.id === state.proInstId) || PRO_INSTRUMENTS[0];
    let draftTu = draftInst.tunings.find(x => x.id === state.dlgDraftTuningId) || draftInst.tunings[0];
    state.dlgDraftCat = draftInst.cat;
    state.dlgDraftInstId = draftInst.id;
    state.dlgDraftTuningId = draftTu.id;

    const browseCat = state.dlgBrowseCat || draftInst.cat || 'chromatic';
    state.dlgBrowseCat = browseCat;

    document.querySelectorAll('#proCatTabs [data-pro-cat]').forEach(b => {
      const cat = b.dataset.proCat;
      const isBrowsed = (cat === browseCat);
      b.classList.toggle('is-active', isBrowsed);
      b.setAttribute('aria-selected', String(isBrowsed));
      const dot = b.querySelector('.rail-sel-dot');
      if (dot) dot.hidden = (cat !== state.dlgDraftCat);
    });

    const draftInstLabel = tPresetName(draftInst, 'name');
    const draftTuLabel = tPresetName(draftTu, 'name');
    const readoutEl = document.getElementById('proDraftReadout');
    readoutEl.textContent = '';
    if (draftInst.isCustom) {
      const tuneSpan = document.createElement('span');
      tuneSpan.className = 'draft-tune-part';
      tuneSpan.textContent = draftInstLabel;
      readoutEl.appendChild(tuneSpan);
    } else {
      const instSpan = document.createElement('span');
      instSpan.className = 'draft-inst-part';
      instSpan.textContent = stripSummaryParen(draftInstLabel);
      const sepSpan = document.createElement('span');
      sepSpan.className = 'draft-sep-arrow';
      sepSpan.setAttribute('aria-hidden', 'true');
      sepSpan.textContent = '›';
      const tuneSpan = document.createElement('span');
      tuneSpan.className = 'draft-tune-part';
      tuneSpan.textContent = stripSummaryParen(draftTuLabel);
      readoutEl.append(instSpan, sepSpan, tuneSpan);
    }

    const hasDraftDiff = (state.dlgDraftInstId !== state.proInstId) || (state.dlgDraftTuningId !== state.proTuningId);
    const statusTag = document.getElementById('proDraftStatusTag');
    statusTag.classList.toggle('is-dirty', hasDraftDiff);
    statusTag.textContent = hasDraftDiff ? t('statusPending') : t('statusActive');

    const isCustomTab = (browseCat === 'custom');
    document.getElementById('proCustomTabToolbar').hidden = !isCustomTab;
    document.getElementById('proCustomResetConfirm').hidden = !(isCustomTab && state.dlgConfirmReset);
    document.getElementById('proInstSecHdr').hidden = isCustomTab;

    const instList = all.filter(i => i.cat === browseCat);
    const instGrid = document.getElementById('proInstGrid');
    const tuningSec = document.getElementById('proTuningSection');
    const tuneGrid = document.getElementById('proTuningGrid');

    instGrid.classList.toggle('is-1col', isCustomTab || browseCat === 'chromatic');
    instGrid.innerHTML = '';

    if (instList.length === 0) {
      instGrid.innerHTML = `<div style="grid-column:1/-1; padding:12px; border-radius:9px; background:var(--surface-well); font-size:11.5px; color:var(--fg-sub); text-align:center; line-height:1.48;">${t('emptyCustomsHtml')}</div>`;
    } else if (isCustomTab) {
      instList.forEach(inst => {
        const isSelected = (inst.id === state.dlgDraftInstId);
        const row = document.createElement('div');
        row.className = 'custom-card-item' + (isSelected ? ' is-selected' : '');
        row.setAttribute('role', 'button');
        row.tabIndex = 0;
        const titleTxt = tPresetName(inst, 'name');
        const subTxt = tPresetName(inst.tunings[0], 'name');
        row.innerHTML = `
          <div style="min-width:0; overflow:hidden;">
            <div style="font-size:11.5px; font-weight:800; overflow:hidden; text-overflow:ellipsis; white-space:nowrap;"></div>
            <div style="font-size:10px; color:var(--fg-sub); margin-top:1px;"></div>
          </div>
          <div style="display:inline-flex; align-items:center; gap:4px; flex:none;">
            <button type="button" class="custom-card-act" data-act="edit">${escapeMarkup(t('btnEditShort'))}</button>
            <button type="button" class="custom-card-act" data-act="json">JSON</button>
            <button type="button" class="custom-card-act is-del" data-act="del">${escapeMarkup(t('btnDelShort'))}</button>
          </div>
        `;
        row.children[0].children[0].textContent = titleTxt;
        row.children[0].children[1].textContent = subTxt;

        row.addEventListener('click', (e) => {
          const actBtn = e.target.closest('button[data-act]');
          if (actBtn) {
            e.stopPropagation();
            const act = actBtn.dataset.act;
            if (act === 'edit') switchProPresetSubView('builder', inst.id);
            else if (act === 'json') copyCustomJsonById(inst.id);
            else if (act === 'del') deleteCustomById(inst.id);
            return;
          }
          playClick();
          if (state.dlgDraftInstId !== inst.id) {
            state.dlgDraftCat = 'custom';
            state.dlgDraftInstId = inst.id;
            state.dlgDraftTuningId = inst.tunings[0].id;
          }
          renderProPresetDialog();
        });
        instGrid.appendChild(row);
      });
    } else {
      instList.forEach(inst => {
        const btn = document.createElement('button');
        btn.type = 'button';
        const isSelected = (inst.id === state.dlgDraftInstId);
        btn.className = 'choice-btn' + (isSelected ? ' is-selected' : '');
        btn.textContent = tPresetName(inst, 'name');
        btn.addEventListener('click', () => {
          playClick();
          if (state.dlgDraftInstId !== inst.id) {
            state.dlgDraftCat = inst.cat;
            state.dlgDraftInstId = inst.id;
            state.dlgDraftTuningId = inst.tunings[0].id;
          }
          renderProPresetDialog();
        });
        instGrid.appendChild(btn);
      });
    }

    if (browseCat === 'chromatic') {
      tuningSec.hidden = false;
      const secTitle = document.getElementById('lblProTuningSecTitle');
      secTitle.textContent = t('lblModeGuide');
      tuneGrid.classList.add('is-1col');
      const isDraftFree = (state.dlgDraftInstId === 'pro_free_custom');
      tuneGrid.innerHTML = `<div style="padding:9px 11px; border-radius:8.5px; background:var(--surface-well); border:1px dashed var(--ghost-border); font-size:11px; color:var(--fg-sub); line-height:1.48;">${
        isDraftFree ? t('guideFreeCustomHtml') : t('guideChromaticHtml')
      }</div>`;
    } else if (isCustomTab) {
      tuningSec.hidden = true;
      tuneGrid.innerHTML = '';
    } else {
      tuningSec.hidden = false;
      const activeInThisTab = instList.find(i => i.id === state.dlgDraftInstId);
      const secTitle = document.getElementById('lblProTuningSecTitle');
      tuneGrid.innerHTML = '';

      if (!activeInThisTab) {
        secTitle.textContent = t('lblSubTuning');
        tuneGrid.classList.add('is-1col');
        tuneGrid.innerHTML = `<div style="padding:8px 10px; border-radius:8.5px; background:var(--surface-well); border:1px dashed var(--ghost-border); font-size:11px; color:var(--fg-sub); line-height:1.45;">${
          t('guidePickInstHtml', { inst: escapeMarkup(draftInstLabel) })
        }</div>`;
      } else {
        tuneGrid.classList.remove('is-1col');
        const activeName = tPresetName(activeInThisTab, 'name');
        secTitle.textContent = t('lblTuningForInst', { inst: activeName });
        activeInThisTab.tunings.forEach(tu => {
          const btn = document.createElement('button');
          btn.type = 'button';
          const isSelectedTu = (tu.id === state.dlgDraftTuningId);
          btn.className = 'choice-btn' + (isSelectedTu ? ' is-selected' : '');
          btn.textContent = tPresetName(tu, 'name');
          btn.addEventListener('click', () => {
            playClick();
            state.dlgDraftTuningId = tu.id;
            renderProPresetDialog();
          });
          tuneGrid.appendChild(btn);
        });
      }
    }

    if (rightPane) {
      rightPane.scrollTop = (lastRenderedBrowseCat === browseCat) ? prevScrollTop : 0;
    }
    lastRenderedBrowseCat = browseCat;
  }

  function switchProPresetSubView(mode, editId = null, seedFromFree = null) {
    const isBuilder = mode === 'builder';
    document.getElementById('proPresetDraftBar').hidden = isBuilder;
    document.getElementById('presetBrowserView').hidden = isBuilder;
    document.getElementById('presetBuilderView').hidden = !isBuilder;
    document.getElementById('btnPresetBuilderBack').hidden = !isBuilder || Boolean(state.savingFromFreeCustom);
    document.getElementById('proPresetHdrActions').hidden = isBuilder;
    document.getElementById('btnCloseProPresetBuilder').hidden = !isBuilder;
    document.getElementById('proPresetDlgTitle').textContent = isBuilder
      ? (state.savingFromFreeCustom ? t('dlgTitleSaveFreeCustom') : t('dlgTitleCustomBuilder'))
      : t('dlgPresetTitle');

    if (isBuilder) {
      state.editingCustomId = editId;
      const found = editId ? state.customPresets.find(c => c.id === editId) : null;
      if (seedFromFree && Array.isArray(seedFromFree.strings) && seedFromFree.strings.length > 0) {
        document.getElementById('inputCustomName').value = seedFromFree.defaultName || t('defaultCustomTuningName');
        document.getElementById('selectCustomNotation').value = seedFromFree.notationCode || 'auto';
        state.draftStrings = JSON.parse(JSON.stringify(seedFromFree.strings));
      } else if (found) {
        const seedDefaults = getDefaultCustomSeeds();
        const seedRef = seedDefaults.find(sd => sd.id === found.id);
        const unmodifiedSeed = seedRef && (found.name === seedRef.name || found.name === seedRef.nameEn || found.name === seedRef.nameKo);
        document.getElementById('inputCustomName').value = unmodifiedSeed ? tPresetName(seedRef, 'name') : found.name;
        document.getElementById('selectCustomNotation').value = encodeNotationCode(found.notation);
        state.draftStrings = JSON.parse(JSON.stringify(found.strings));
      } else {
        document.getElementById('inputCustomName').value = t('defaultCustomTuningName');
        document.getElementById('selectCustomNotation').value = 'auto';
        state.draftStrings = mkStrings([40, 45, 50, 55, 59, 64]).map(s => Object.assign({ alias: '' }, s));
      }
      renderCustomStringsEditor();
    }
  }

  function getBuilderNoteOptions() {
    const sys = NOTE_SYSTEMS[state.naming] || NOTE_SYSTEMS.english;
    const notSel = document.getElementById('selectCustomNotation');
    const rule = decodeNotationCode(notSel ? notSel.value : 'auto');
    const accMap = sys[rule.acc] || sys.auto;
    return Array.from({ length: 12 }, (_, pc) => {
      if (rule.white === 'flat_cb_fb' && sys.wFlat[pc]) return sys.wFlat[pc];
      if (rule.white === 'sharp_es_bs' && sys.wSharp[pc]) return sys.wSharp[pc];
      return { n: sys.nat[pc] || accMap[pc] || STD_EN_NOTES[pc], s: 0 };
    });
  }

  function buildOctaveOptions(pc, selected, octaveShift) {
    let options = '';
    for (let octave = 0; (octave + 1) * 12 + pc <= 108; octave++) {
      options += `<option value="${octave}" ${octave === selected ? 'selected' : ''}>Oct ${octave + octaveShift}</option>`;
    }
    return options;
  }

  function renderCustomStringsEditor() {
    const box = document.getElementById('customStringsEditor');
    const len = state.draftStrings.length;
    const noteOptions = getBuilderNoteOptions();
    box.innerHTML = state.draftStrings.map((s, idx) => {
      s.num = len - idx;
      const oct = Math.floor(s.midi / 12) - 1;
      const pc = ((s.midi % 12) + 12) % 12;
      const nOpts = noteOptions.map(({ n }, ni) => `<option value="${ni}" ${ni === pc ? 'selected' : ''}>${escapeMarkup(n)}</option>`).join('');
      const oOpts = buildOctaveOptions(pc, oct, noteOptions[pc].s);
      return `
        <div class="custom-row-grid">
          <span class="font-mono-num" style="font-size:11px; font-weight:800; color:var(--fg-sub);">#${s.num}</span>
          <select data-cidx="${idx}" data-cfield="pc" class="studio-field" style="height:28px; padding:0 4px;">${nOpts}</select>
          <select data-cidx="${idx}" data-cfield="oct" class="studio-field font-mono-num" style="height:28px; padding:0 4px;">${oOpts}</select>
          <input data-cidx="${idx}" data-cfield="cents" type="number" min="-50" max="50" step="0.5" value="${s.centsOffset || 0}" class="studio-field font-mono-num" style="height:28px; padding:0 5px;" />
          <input data-cidx="${idx}" data-cfield="alias" type="text" maxlength="6" placeholder="${escapeMarkup(t('phBuilderAlias'))}" value="${escapeMarkup(s.alias || '')}" class="studio-field" style="height:28px; padding:0 5px;" />
          <button type="button" data-cdel="${idx}" style="color:#fb7185; font-weight:900;">×</button>
        </div>
      `;
    }).join('');

    box.querySelectorAll('select, input').forEach(el => {
      el.addEventListener('change', () => {
        const idx = parseInt(el.dataset.cidx, 10);
        const item = state.draftStrings[idx];
        if (!item) return;
        const curOct = Math.floor(item.midi / 12) - 1;
        const curPc = ((item.midi % 12) + 12) % 12;
        if (el.dataset.cfield === 'pc') {
          const nextPc = Number(el.value);
          const displayOct = curOct + noteOptions[curPc].s;
          const nextShift = noteOptions[nextPc].s;
          const maxOct = nextPc === 0 ? 8 : 7;
          const nextOct = Math.max(0, Math.min(maxOct, displayOct - nextShift));
          item.midi = (nextOct + 1) * 12 + nextPc;
          const octaveInput = box.querySelector(`[data-cidx="${idx}"][data-cfield="oct"]`);
          if (octaveInput) octaveInput.innerHTML = buildOctaveOptions(nextPc, nextOct, nextShift);
        } else if (el.dataset.cfield === 'oct') {
          item.midi = (Number(el.value) + 1) * 12 + curPc;
        } else if (el.dataset.cfield === 'cents') {
          item.centsOffset = Math.max(-50, Math.min(50, parseFloat(el.value) || 0));
          el.value = String(item.centsOffset);
        } else if (el.dataset.cfield === 'alias') {
          item.alias = el.value.trim();
        }
      });
    });
    box.querySelectorAll('[data-cdel]').forEach(btn => {
      btn.addEventListener('click', () => {
        if (state.draftStrings.length <= 1) return;
        state.draftStrings.splice(parseInt(btn.dataset.cdel, 10), 1);
        renderCustomStringsEditor();
      });
    });
  }

  // ======================================================================
  // 14. Event Listeners Wiring
  // ======================================================================
  function bindDetentSlider(input, centerVal, tol, cb) {
    let snapped = false;
    input.addEventListener('input', () => {
      let v = parseFloat(input.value);
      const curTol = (typeof tol === 'function') ? tol() : tol;
      if (Math.abs(v - centerVal) <= curTol) {
        v = centerVal;
        input.value = String(centerVal);
        if (!snapped) { snapped = true; playClick(true); }
      } else {
        snapped = false;
      }
      cb(v);
    });
  }

  // External-only Basic / Pro Switch
  document.querySelectorAll('[data-tier-switch]').forEach(btn => {
    btn.addEventListener('click', () => {
      const target = btn.dataset.tierSwitch;
      if (state.appMode === target) return;
      playClick(true);
      if (state.pitchEditOpen) closePitchEditDock(false);
      setBasicPresetMenuOpen(false);
      state.chrOctPopOpen = false;
      state.appMode = target;
      state.selectedStrIdx = 0;
      recalcPitch();
      syncUI();
    });
  });

  // Basic Preset Popover
  const basicPop = document.getElementById('basicPresetPopover');
  const basicTrigger = document.getElementById('btnBasicPresetTrigger');
  function setBasicPresetMenuOpen(open) {
    basicPop.hidden = !open;
    basicTrigger.setAttribute('aria-expanded', String(open));
  }
  basicTrigger.addEventListener('click', (e) => {
    e.stopPropagation();
    playClick();
    setBasicPresetMenuOpen(basicPop.hidden);
  });
  document.querySelectorAll('[data-basic-preset]').forEach(btn => {
    btn.addEventListener('click', () => {
      playClick(true);
      state.basicPresetId = btn.dataset.basicPreset;
      state.selectedStrIdx = 0;
      setBasicPresetMenuOpen(false);
      basicTrigger.focus();
      recalcPitch();
      syncUI();
    });
  });
  document.addEventListener('pointerdown', (e) => {
    if (!basicPop.hidden && !basicPop.contains(e.target) && !basicTrigger.contains(e.target)) {
      setBasicPresetMenuOpen(false);
    }
  });
  document.addEventListener('keydown', (e) => {
    if (e.key === 'Escape' && !basicPop.hidden && !document.querySelector('dialog[open]')) {
      setBasicPresetMenuOpen(false);
      basicTrigger.focus();
    }
  });

  // Tune Mode
  document.querySelectorAll('[data-tune-mode]').forEach(btn => {
    btn.addEventListener('click', () => {
      const m = btn.dataset.tuneMode === 'POLY' ? 'POLY' : 'MONO';
      const info = getActivePresetInfo();
      if (m === 'POLY' && !info.polyAllowed) return;
      playClick();
      if (m === 'POLY' && state.pitchEditOpen) {
        closePitchEditDock(false);
      }
      state.tuneMode = m;
      state.resolvedMode = m;
      if (m === 'POLY' && info.strings.length > 0) {
        state.autoString = true;
      }
      recalcPitch();
      syncUI();
    });
  });

  // Reference Drone (Pro Hardware Switch — Basic speaker removed for clean layout)
  document.getElementById('btnProDrone').addEventListener('click', () => { playClick(true); toggleDrone(); });

  // Switch to Basic safety: turn off Pro continuous drone & clear stomp mute if active
  document.querySelectorAll('[data-tier-switch="basic"]').forEach(btn => {
    btn.addEventListener('click', () => {
      state.tunerMuted = false;
      if (state.droneOn) toggleDrone(false);
    });
  });

  function toggleProTunerMute() {
    state.tunerMuted = !state.tunerMuted;
    playFootswitchClunk(state.tunerMuted);
    updateDronePitch();
    syncUI();
    updateCanvasBackingFromHost(canvas.parentElement);
  }
  document.getElementById('btnProFootswitch').addEventListener('click', toggleProTunerMute);
  document.getElementById('proScreenMutePill').addEventListener('click', toggleProTunerMute);
  document.getElementById('btnProHudMuteToggle').addEventListener('click', toggleProTunerMute);

  // Pro Instant Semitone Rocker [ ▼ ♭ │ ♯ ▲ ] + Pitch Edit Dock Trigger
  function handleProQuickSemitone(delta) {
    const info = getActivePresetInfo();
    const count = info.strings.length;
    if (count === 0) {
      // Chromatic: lock & step target note +/- 1 semitone immediately
      state.autoString = false;
      const nextMidi = Math.max(12, Math.min(108, (typeof state.detectedMidi === 'number' ? state.detectedMidi : 69) + delta));
      state.detectedMidi = nextMidi;
      recalcPitch();
      playClick(nextMidi === 69);
      if (!state.droneOn && state.inputSource === 'sim' && !state.tunerMuted) playPluck(state.targetFreq);
      syncUI();
      return;
    }
    if (count === 1 && state.autoString) {
      state.selectedStrIdx = 0;
      state.autoString = false;
    }
    if (state.autoString && !state.pitchEditOpen) {
      playClick();
      showToast(t('msgSelectStrFirst'));
      return;
    }
    if (state.tuneMode !== 'MONO' && !(state.pitchEditOpen && state.pedScope === 'all' && count > 1)) {
      state.tuneMode = 'MONO';
      state.resolvedMode = 'MONO';
      state.autoString = false;
    }
    if (state.pitchEditOpen && state.pedScope === 'all' && count > 1) {
      stepAllStringsSemitone(delta);
    } else {
      stepActiveStringSemitone(delta);
    }
  }
  document.getElementById('btnProQuickSemiDown').addEventListener('click', () => handleProQuickSemitone(-1));
  document.getElementById('btnProQuickSemiUp').addEventListener('click', () => handleProQuickSemitone(+1));

  document.getElementById('btnProPitchEdit').addEventListener('click', () => {
    if (state.pitchEditOpen) closePitchEditDock(false);
    else openPitchEditDock();
  });

  function handleBasicSemitoneStep(delta) {
    const info = getActivePresetInfo();
    if (!info.strings.length) return;
    const canStep = (!state.autoString && state.resolvedMode !== 'POLY');
    if (!canStep) {
      playClick();
      showToast(t('msgSelectStrFirst'));
      return;
    }
    stepActiveStringSemitone(delta);
  }
  document.getElementById('btnBasicSemiDown').addEventListener('click', () => handleBasicSemitoneStep(-1));
  document.getElementById('btnBasicSemiUp').addEventListener('click', () => handleBasicSemitoneStep(+1));
  document.getElementById('btnPedCancel').addEventListener('click', () => {
    playClick();
    closePitchEditDock(true);
    showToast(t('toastEditCanceled'));
  });
  document.getElementById('btnPedDone').addEventListener('click', () => {
    playClick(true);
    closePitchEditDock(false);
  });

  function stepActiveStringSemitone(delta) {
    const info = getActivePresetInfo();
    if (!info.strings.length) return;
    const selS = info.strings[state.selectedStrIdx];
    if (info.isFreeCustom && selS) {
      ensureFreeCustomMutableStrings();
      const targetObj = state.liveCustomStrings.find(x => x.num === selS.num);
      if (!targetObj) return;
      const nextMidi = targetObj.midi + delta;
      if (nextMidi < 12 || nextMidi > 108) {
        playClick();
        showToast(t('toastPitchRangeLimit'));
        return;
      }
      if (state.pitchEditOpen) pedVisualOffset += delta;
      targetObj.midi = nextMidi;
      syncGlobalShiftIfUniform(getActivePresetInfo());
      recalcPitch();
      playClick(state.pitchEditOpen && getFreeEditTempShift(targetObj) === 0);
      if (!state.tunerMuted) playPluck(state.targetFreq);
      renderHeadstockOrProStrings();
      if (state.pitchEditOpen) animatePedOffsetToZero(PED_GLIDE_MS);
      return;
    }
    const cur = getStringSemitoneShift(info.presetKey, state.selectedStrIdx);
    const bounds = getSemitoneBoundsForString(info.presetKey, selS ? selS.midi : 60);
    const target = cur + delta;
    if (target < bounds.min || target > bounds.max) {
      playClick();
      showToast(state.appMode === 'basic' ? t('toastBasicRangeLimit') : t('toastPitchRangeLimit'));
      return;
    }
    if (state.pitchEditOpen) pedVisualOffset += delta;
    setStringSemitoneShiftAbs(info.presetKey, state.selectedStrIdx, target, selS ? selS.midi : null);
    syncGlobalShiftIfUniform(getActivePresetInfo());
    recalcPitch();
    playClick(target === 0);
    playPluck(state.targetFreq);
    renderHeadstockOrProStrings();
    if (state.pitchEditOpen) animatePedOffsetToZero(PED_GLIDE_MS);
  }
  document.getElementById('btnPedScopeSingle').addEventListener('click', () => {
    playClick();
    resetPedRulerMotion();
    state.pedScope = 'single';
    state.autoString = false;
    if (state.tuneMode !== 'MONO') {
      state.tuneMode = 'MONO';
      state.resolvedMode = 'MONO';
    }
    syncUI();
  });
  document.getElementById('btnPedScopeAll').addEventListener('click', () => {
    playClick();
    resetPedRulerMotion();
    state.pedScope = 'all';
    renderPitchEditDock();
  });
  document.getElementById('btnPedSemitoneDown').addEventListener('click', () => {
    const info = getActivePresetInfo();
    if (state.pedScope === 'all' && info.strings.length > 1) stepAllStringsSemitone(-1);
    else stepActiveStringSemitone(-1);
  });
  document.getElementById('btnPedSemitoneUp').addEventListener('click', () => {
    const info = getActivePresetInfo();
    if (state.pedScope === 'all' && info.strings.length > 1) stepAllStringsSemitone(+1);
    else stepActiveStringSemitone(+1);
  });

  document.getElementById('basicBassMonoHint').addEventListener('click', () => {
    playClick(true);
    state.tuneMode = 'MONO';
    state.resolvedMode = 'MONO';
    syncUI();
    showToast(t('toastBassMonoSwitched'));
  });

  function normalizeProModIfMatchesBase() {
    if (!state.liveCustomActive) return;
    const all = getAllProInstruments();
    const curInst = all.find(i => i.id === state.proInstId);
    if (!curInst) return;
    const curTu = curInst.tunings.find(x => x.id === state.proTuningId) || curInst.tunings[0];
    if (!curTu || curTu.strings.length !== state.liveCustomStrings.length) return;
    if (hasAnySemitoneShift('pro_live_custom', state.liveCustomStrings.length)) return;

    const baseSorted = curTu.strings.slice().sort((a, b) => a.num - b.num);
    const modSorted = state.liveCustomStrings.slice().sort((a, b) => a.num - b.num);
    const exactSame = baseSorted.every((bs, i) => bs.num === modSorted[i].num && bs.midi === modSorted[i].midi);
    if (exactSame) {
      state.liveCustomActive = false;
      state.liveCustomStrings = [];
      state.liveLowExtCount = 0;
      state.liveHighExtCount = 0;
      state.liveRemovedLow = [];
      state.liveRemovedHigh = [];
      resetPresetSemitoneShifts(curTu.id, 50);
    }
  }

  ['btnBasicResetStrings', 'btnProResetStrings', 'btnPedResetAll'].forEach(id => {
    document.getElementById(id).addEventListener('click', () => {
      playClick(true);
      const info = getActivePresetInfo();

      // Free Custom in-dock [Reset]: restore every string to pre-dock entry baseline (0) while keeping dock open
      if (id === 'btnPedResetAll' && info.isFreeCustom && state.pitchEditOpen) {
        let freeResetGlide = 0;
        if (info.strings.length > 0) {
          if (state.pedScope === 'all' && info.strings.length > 1) {
            freeResetGlide = -getAllStringShiftSummary(info).val;
          } else {
            const curIdx = Math.max(0, Math.min(state.selectedStrIdx, info.strings.length - 1));
            freeResetGlide = -getFreeEditTempShift(info.strings[curIdx]);
          }
        }
        ensureFreeCustomMutableStrings();
        state.liveCustomStrings.forEach(st => {
          st.midi = getFreeEditBaseMidi(st);
        });
        state.pitchEditFreeGlobalShift = 0;
        if (freeResetGlide !== 0) pedVisualOffset += freeResetGlide;
        recalcPitch();
        if (state.inputSource === 'sim' && !state.tunerMuted) playPluck(state.targetFreq);
        renderHeadstockOrProStrings();
        if (freeResetGlide !== 0) animatePedOffsetToZero(PED_GLIDE_MS);
        showToast(t('toastFreeResetPreDock'));
        return;
      }

      let resetGlideDelta = 0;
      if (state.pitchEditOpen && info.strings.length > 0 && !info.isFreeCustom) {
        if (state.pedScope === 'all' && info.strings.length > 1) {
          resetGlideDelta = -getAllStringShiftSummary(info).val;
        } else {
          const curIdx = Math.max(0, Math.min(state.selectedStrIdx, info.strings.length - 1));
          resetGlideDelta = -getStringSemitoneShift(info.presetKey, curIdx);
        }
      }
      resetPresetSemitoneShifts(info.presetKey, Math.max(50, info.strings.length));
      if (info.baseTuningId) resetPresetSemitoneShifts(info.baseTuningId, 50);
      if (state.appMode === 'pro' && state.liveCustomActive) {
        const wasFree = Boolean(info.isFreeCustom);
        state.liveCustomActive = false;
        state.liveCustomStrings = [];
        state.liveLowExtCount = 0;
        state.liveHighExtCount = 0;
        state.liveRemovedLow = [];
        state.liveRemovedHigh = [];
        resetPresetSemitoneShifts('pro_live_custom', 50);
        state.selectedStrIdx = 0;
        recalcPitch();
        syncUI();
        showToast(wasFree ? t('toastFreeResetA3') : t('toastPresetRestored'));
        return;
      }
      if (resetGlideDelta !== 0) pedVisualOffset += resetGlideDelta;
      recalcPitch();
      renderHeadstockOrProStrings();
      if (resetGlideDelta !== 0) animatePedOffsetToZero(PED_GLIDE_MS);
      showToast(t('toastAllStringsReset'));
    });
  });

  function handleProAddStringClick() {
    const info = getActivePresetInfo();
    if (info.strings.length >= 49) return;
    playClick(true);
    resetPedRulerMotion();

    // From Chromatic (0 strings) -> enter disposable 1-Str Free Custom immediately
    if (info.strings.length === 0) {
      const startMidi = Math.max(12, Math.min(108, Math.round(state.detectedMidi || 57)));
      clearAllProModOverrides();
      state.proCategory = 'chromatic';
      state.proInstId = 'pro_free_custom';
      state.proTuningId = 'pro_free_1str';
      state.dlgBrowseCat = 'chromatic';
      state.dlgDraftCat = 'chromatic';
      state.dlgDraftInstId = 'pro_free_custom';
      state.dlgDraftTuningId = 'pro_free_1str';
      state.liveOriginPreset = { cat: 'chromatic', instId: 'pro_free_custom', tuningId: 'pro_free_1str' };
      if (startMidi !== 57) {
        state.liveCustomActive = true;
        state.liveCustomStrings = [{ num: 1, midi: startMidi, centsOffset: 0, alias: '' }];
      }
      syncNotationFromProTuning(null, null);
      state.selectedStrIdx = 0;
      state.autoString = true;
      recalcPitch();
      if (state.inputSource === 'sim') playPluck(state.targetFreq);
      syncUI();
      const fp = formatNote(startMidi);
      showToast(t('toastEnteredFreeCustom', { note: `${fp.name}${fp.octave}` }));
      return;
    }

    if (!state.liveCustomActive) {
      const all = getAllProInstruments();
      const curInst = all.find(i => i.id === state.proInstId) || PRO_INSTRUMENTS[1];
      const curTu = curInst.tunings.find(x => x.id === state.proTuningId) || curInst.tunings[0];
      state.liveOriginPreset = { cat: curInst.cat, instId: curInst.id, tuningId: curTu.id };
      state.liveLowExtCount = 0;
      state.liveHighExtCount = 0;
      state.liveRemovedLow = [];
      state.liveRemovedHigh = [];
      const curOrdered = info.strings;
      state.liveCustomStrings = curTu.strings.map(origS => {
        const dispIdx = curOrdered.findIndex(x => x.num === origS.num);
        const sh = dispIdx >= 0 ? getStringSemitoneShift(info.presetKey, dispIdx) : 0;
        return { num: origS.num, midi: Math.max(12, Math.min(108, origS.midi + sh)), centsOffset: origS.centsOffset || 0, alias: sh === 0 ? (origS.alias || '') : '' };
      });
      resetPresetSemitoneShifts(info.presetKey, 50);
      resetPresetSemitoneShifts('pro_live_custom', 50);
      state.liveCustomActive = true;
    } else {
      const curOrdered = info.strings;
      state.liveCustomStrings = state.liveCustomStrings.map(origS => {
        const dispIdx = curOrdered.findIndex(x => x.num === origS.num);
        const sh = dispIdx >= 0 ? getStringSemitoneShift('pro_live_custom', dispIdx) : 0;
        return { num: origS.num, midi: Math.max(12, Math.min(108, origS.midi + sh)), centsOffset: origS.centsOffset || 0, alias: sh === 0 ? (origS.alias || '') : '' };
      });
      resetPresetSemitoneShifts('pro_live_custom', 50);
    }

    const ascSeq = isActivePresetAscSeq();
    const pitchDir = ascSeq ? (state.addDirection === 'low' ? 'high' : 'low') : state.addDirection;
    let inf;
    let restoredSpec = null;
    if (pitchDir === 'low' && state.liveRemovedLow.length > 0) {
      restoredSpec = state.liveRemovedLow.pop();
      inf = { midi: restoredSpec.midi, reason: t('extReasonRestored') };
    } else if (pitchDir === 'high' && state.liveRemovedHigh.length > 0) {
      restoredSpec = state.liveRemovedHigh.pop();
      inf = { midi: restoredSpec.midi, reason: t('extReasonRestored') };
    } else {
      inf = inferSmartAddedMidi(state.liveCustomStrings, pitchDir);
    }

    let addedNum = 1;
    const newStrObj = {
      num: 1,
      midi: inf.midi,
      centsOffset: restoredSpec ? (restoredSpec.centsOffset || 0) : 0,
      alias: restoredSpec ? (restoredSpec.alias || '') : ''
    };
    if (ascSeq) {
      if (state.addDirection === 'low') {
        // Last (#N) end -> append at high end
        const maxNum = state.liveCustomStrings.reduce((m, s) => Math.max(m, s.num), 0);
        addedNum = maxNum + 1;
        newStrObj.num = addedNum;
        state.liveCustomStrings.push(newStrObj);
      } else {
        // First (#1) end -> prepend at #1 low end
        state.liveCustomStrings.forEach(s => { s.num += 1; });
        addedNum = 1;
        newStrObj.num = 1;
        state.liveCustomStrings.unshift(newStrObj);
      }
    } else if (state.addDirection === 'low') {
      const maxNum = state.liveCustomStrings.reduce((m, s) => Math.max(m, s.num), 0);
      addedNum = maxNum + 1;
      newStrObj.num = addedNum;
      state.liveCustomStrings.unshift(newStrObj);
      if (state.pitchEditOpen && state.pitchEditFreeBaseMap) {
        state.pitchEditFreeBaseMap[addedNum] = newStrObj.midi;
      }
    } else {
      state.liveCustomStrings.forEach(s => { s.num += 1; });
      addedNum = 1;
      newStrObj.num = 1;
      state.liveCustomStrings.push(newStrObj);
      if (state.pitchEditOpen && state.pitchEditFreeBaseMap) {
        const shiftedMap = { 1: newStrObj.midi };
        Object.keys(state.pitchEditFreeBaseMap).forEach(k => {
          shiftedMap[parseInt(k, 10) + 1] = state.pitchEditFreeBaseMap[k];
        });
        state.pitchEditFreeBaseMap = shiftedMap;
      }
    }

    normalizeProModIfMatchesBase();
    const nextInfo = getActivePresetInfo();
    const selIdx = nextInfo.strings.findIndex(s => s.num === addedNum);
    state.selectedStrIdx = selIdx >= 0 ? selIdx : 0;
    recalcPitch();
    if (state.inputSource === 'sim') playPluck(state.targetFreq);
    syncUI();

    const fp = formatNote(inf.midi);
    showToast(t('toastAddedString', { num: addedNum, note: `${fp.name}${fp.octave}`, reason: inf.reason }));
  }
  document.getElementById('btnProStrAdd').addEventListener('click', handleProAddStringClick);
  document.getElementById('btnProChrAddStr').addEventListener('click', handleProAddStringClick);
  document.getElementById('btnProStrDirToggle').addEventListener('click', () => {
    state.addDirection = (state.addDirection === 'low') ? 'high' : 'low';
    playClick(state.addDirection === 'high');
    syncUI();
    const info = getActivePresetInfo();
    const visSide = getProVisualAddSide();
    const roleTxt = getProAddDirRoleText(info.strings);
    showToast(visSide === 'left' ? t('toastDirLeft', { role: roleTxt }) : t('toastDirRight', { role: roleTxt }));
  });

  document.getElementById('btnProStrRemove').addEventListener('click', () => {
    const info = getActivePresetInfo();
    if (info.strings.length === 0) return;
    if (info.strings.length <= 1 && !info.isFreeCustom) return;
    playClick(true);
    resetPedRulerMotion();

    // Stepping down from 1-Str Free Custom returns cleanly to 0-Str Chromatic
    if (info.isFreeCustom && info.strings.length === 1) {
      clearAllProModOverrides();
      state.proCategory = 'chromatic';
      state.proInstId = 'pro_chromatic';
      state.proTuningId = 'pro_chr_all';
      state.dlgBrowseCat = 'chromatic';
      state.dlgDraftCat = 'chromatic';
      state.dlgDraftInstId = 'pro_chromatic';
      state.dlgDraftTuningId = 'pro_chr_all';
      state.autoString = true;
      syncNotationFromProTuning(null);
      recalcPitch();
      syncUI();
      showToast(t('toastExitedFreeCustom'));
      return;
    }

    if (!state.liveCustomActive) {
      const all = getAllProInstruments();
      const curInst = all.find(i => i.id === state.proInstId) || PRO_INSTRUMENTS[1];
      const curTu = curInst.tunings.find(x => x.id === state.proTuningId) || curInst.tunings[0];
      state.liveOriginPreset = { cat: curInst.cat, instId: curInst.id, tuningId: curTu.id };
      state.liveLowExtCount = 0;
      state.liveHighExtCount = 0;
      state.liveRemovedLow = [];
      state.liveRemovedHigh = [];
      state.liveCustomStrings = curTu.strings.map(origS => {
        const dispIdx = info.strings.findIndex(x => x.num === origS.num);
        const sh = dispIdx >= 0 ? getStringSemitoneShift(info.presetKey, dispIdx) : 0;
        return { num: origS.num, midi: Math.max(12, Math.min(108, origS.midi + sh)), centsOffset: origS.centsOffset || 0, alias: sh === 0 ? (origS.alias || '') : '' };
      });
      resetPresetSemitoneShifts(info.presetKey, 50);
      resetPresetSemitoneShifts('pro_live_custom', 50);
      state.liveCustomActive = true;
    } else {
      state.liveCustomStrings = state.liveCustomStrings.map(origS => {
        const dispIdx = info.strings.findIndex(x => x.num === origS.num);
        const sh = dispIdx >= 0 ? getStringSemitoneShift('pro_live_custom', dispIdx) : 0;
        return { num: origS.num, midi: Math.max(12, Math.min(108, origS.midi + sh)), centsOffset: origS.centsOffset || 0, alias: sh === 0 ? (origS.alias || '') : '' };
      });
      resetPresetSemitoneShifts('pro_live_custom', 50);
    }

    const originBase = getLiveOriginBaseStrings();
    const preCount = state.liveCustomStrings.length;
    const shouldRecordRemoved = !originBase.isFreeCustom && preCount <= originBase.strings.length;

    const ascSeq = isActivePresetAscSeq();
    if (ascSeq) {
      if (state.addDirection === 'low') {
        // Last (#N) end -> remove from high end (#N)
        const [removed] = state.liveCustomStrings.splice(state.liveCustomStrings.length - 1, 1);
        if (shouldRecordRemoved && removed) {
          state.liveRemovedHigh.push({ midi: removed.midi, centsOffset: removed.centsOffset || 0, alias: removed.alias || '' });
        }
      } else {
        // First (#1) end -> remove from #1 low end
        const [removed] = state.liveCustomStrings.splice(0, 1);
        state.liveCustomStrings.forEach((s, idx) => { s.num = idx + 1; });
        if (shouldRecordRemoved && removed) {
          state.liveRemovedLow.push({ midi: removed.midi, centsOffset: removed.centsOffset || 0, alias: removed.alias || '' });
        }
      }
    } else if (state.addDirection === 'low') {
      let maxIdx = 0;
      for (let i = 1; i < state.liveCustomStrings.length; i++) {
        if (state.liveCustomStrings[i].num > state.liveCustomStrings[maxIdx].num) maxIdx = i;
      }
      const [removed] = state.liveCustomStrings.splice(maxIdx, 1);
      if (removed && state.pitchEditOpen && state.pitchEditFreeBaseMap) {
        delete state.pitchEditFreeBaseMap[removed.num];
      }
      if (shouldRecordRemoved && removed) {
        state.liveRemovedLow.push({ midi: removed.midi, centsOffset: removed.centsOffset || 0, alias: removed.alias || '' });
      }
    } else {
      let minIdx = 0;
      for (let i = 1; i < state.liveCustomStrings.length; i++) {
        if (state.liveCustomStrings[i].num < state.liveCustomStrings[minIdx].num) minIdx = i;
      }
      const [removed] = state.liveCustomStrings.splice(minIdx, 1);
      state.liveCustomStrings.forEach((s, idx, a) => { s.num = a.length - idx; });
      if (removed && state.pitchEditOpen && state.pitchEditFreeBaseMap) {
        const downMap = {};
        Object.keys(state.pitchEditFreeBaseMap).forEach(k => {
          const nk = parseInt(k, 10);
          if (nk > removed.num) downMap[nk - 1] = state.pitchEditFreeBaseMap[k];
          else if (nk < removed.num) downMap[nk] = state.pitchEditFreeBaseMap[k];
        });
        state.pitchEditFreeBaseMap = downMap;
      }
      if (shouldRecordRemoved && removed) {
        state.liveRemovedHigh.push({ midi: removed.midi, centsOffset: removed.centsOffset || 0, alias: removed.alias || '' });
      }
    }

    normalizeProModIfMatchesBase();
    const nextInfo = getActivePresetInfo();
    state.selectedStrIdx = Math.max(0, Math.min(state.selectedStrIdx, nextInfo.strings.length - 1));
    recalcPitch();
    syncUI();
  });

  document.getElementById('btnProChromatic').addEventListener('click', () => {
    playClick(true);
    const info = getActivePresetInfo();
    if (info.strings.length === 0) {
      state.liveCustomActive = false;
      state.autoString = true;
      const all = getAllProInstruments();
      const last = state.lastProPreset || { cat: 'guitar', instId: 'gtr6', tuningId: 'gtr6_std' };
      const targetInst = all.find(i => i.id === last.instId && i.id !== 'pro_chromatic' && !i.isFreeCustom)
        || PRO_INSTRUMENTS.find(i => i.id === 'gtr6')
        || PRO_INSTRUMENTS[1];
      const targetTu = targetInst.tunings.find(x => x.id === last.tuningId) || targetInst.tunings[0];

      state.proCategory = targetInst.cat;
      state.proInstId = targetInst.id;
      state.proTuningId = targetTu.id;
      syncNotationFromProTuning(targetTu, targetInst);
      state.selectedStrIdx = 0;
      recalcPitch();
      syncUI();
      return;
    }

    if (state.proInstId !== 'pro_chromatic' && state.proInstId !== 'pro_free_custom') {
      state.lastProPreset = {
        cat: state.proCategory,
        instId: state.proInstId,
        tuningId: state.proTuningId
      };
    }
    clearAllProModOverrides();
    state.autoString = true;
    state.proCategory = 'chromatic';
    state.proInstId = 'pro_chromatic';
    state.proTuningId = 'pro_chr_all';
    syncNotationFromProTuning(null);
    if (state.pitchEditOpen) closePitchEditDock(false);
    recalcPitch();
    syncUI();
  });

  function positionProOctPopover() {
    const pop = document.getElementById('proChrOctPopover');
    const anchor = document.getElementById('proChrOctAnchor');
    if (!pop || !anchor || pop.hidden) return;
    const ar = anchor.getBoundingClientRect();
    const pr = pop.getBoundingClientRect();
    const vw = window.innerWidth;
    const vh = window.innerHeight;
    const margin = 8;
    const gap = 7;
    const anchorX = ar.left + ar.width / 2;
    const left = Math.max(margin, Math.min(vw - pr.width - margin, anchorX - pr.width / 2));
    const above = ar.bottom + gap + pr.height > vh - margin && ar.top > vh - ar.bottom;
    const preferredTop = above ? ar.top - pr.height - gap : ar.bottom + gap;
    const top = Math.max(margin, Math.min(vh - pr.height - margin, preferredTop));
    const arrow = Math.max(12, Math.min(pr.width - 12, anchorX - left));
    pop.style.setProperty('--oct-pop-left', `${left}px`);
    pop.style.setProperty('--oct-pop-top', `${top}px`);
    pop.style.setProperty('--oct-arrow-x', `${arrow}px`);
    pop.dataset.placement = above ? 'above' : 'below';
  }

  function setChromaticOctave(targetOct, fromPopover = false) {
    const nextOct = Math.max(0, Math.min(8, Math.round(targetOct)));
    const info = getActivePresetInfo();
    const transSemi = getActiveTranspositionSemi(info);
    if (nextOct < getWrittenOctave(12, transSemi) || nextOct > getWrittenOctave(108, transSemi)) return;
    const rawConcert = getConcertMidiInOctave(nextOct, state.detectedMidi, transSemi);
    const clampedConcert = Math.max(12, Math.min(108, rawConcert));

    state.detectedMidi = clampedConcert;
    if (fromPopover) state.chrOctPopOpen = false;

    playClick(nextOct === 4);
    recalcPitch();
    if (!state.droneOn && state.inputSource === 'sim' && !state.tunerMuted) {
      playPluck(state.detectedFreq);
    }
    syncUI();

    if (rawConcert !== clampedConcert) {
      const endNote = clampedConcert === 108 ? 'C₈' : 'C₀';
      const hz = state.targetFreq.toFixed(2);
      showToast(t('toastClampedToLimit', { note: endNote, hz }));
    }
  }

  function stepChromaticOctave(delta) {
    setChromaticOctave(state.chromaticOctave + delta, false);
  }
  document.getElementById('btnProChrOctDown').addEventListener('click', () => stepChromaticOctave(-1));
  document.getElementById('btnProChrOctUp').addEventListener('click', () => stepChromaticOctave(+1));
  document.getElementById('btnProChrOctCenter').addEventListener('click', (ev) => {
    ev.stopPropagation();
    playClick();
    state.chrOctPopOpen = !state.chrOctPopOpen;
    syncUI();
  });

  document.addEventListener('click', (ev) => {
    if (!state.chrOctPopOpen) return;
    const anchor = document.getElementById('proChrOctAnchor');
    if (anchor && !anchor.contains(ev.target)) {
      state.chrOctPopOpen = false;
      syncUI();
    }
  });
  document.addEventListener('keydown', (ev) => {
    if (ev.key === 'Escape' && state.chrOctPopOpen) {
      state.chrOctPopOpen = false;
      syncUI();
    }
  });
  window.addEventListener('resize', positionProOctPopover, { passive: true });
  document.querySelector('.pro-deck').addEventListener('scroll', positionProOctPopover, { passive: true });

  document.getElementById('btnProShow12Bar').addEventListener('click', () => {
    playClick();
    state.showChromaticBar = !state.showChromaticBar;
    if (!state.showChromaticBar) {
      state.autoString = true;
    }
    syncUI();
  });
  document.getElementById('btnOpenProPresets').addEventListener('click', () => {
    playClick();
    if (state.pitchEditOpen) closePitchEditDock(false);
    const all = getAllProInstruments();
    const curInst = all.find(i => i.id === state.proInstId) || PRO_INSTRUMENTS[0];
    const curTu = curInst.tunings.find(x => x.id === state.proTuningId) || curInst.tunings[0];
    state.proCategory = curInst.cat;
    state.dlgBrowseCat = curInst.cat;
    state.dlgDraftCat = curInst.cat;
    state.dlgDraftInstId = curInst.id;
    state.dlgDraftTuningId = curTu.id;
    state.dlgConfirmReset = false;
    state.savingFromFreeCustom = false;
    switchProPresetSubView('browser');
    renderProPresetDialog();
    proPresetDialog.showModal();
  });

  function setProA4(val) {
    state.proA4 = Math.round(Math.max(390, Math.min(490, val)) * 10) / 10;
    recalcPitch();
    syncUI();
  }
  document.querySelectorAll('[data-a4-quick]').forEach(btn => {
    btn.addEventListener('click', () => {
      const targetHz = parseFloat(btn.dataset.a4Quick);
      playClick(true);
      setProA4(targetHz);
    });
  });
  document.getElementById('btnProA4Center').addEventListener('click', () => {
    playClick();
    showProSettingsView('dsp');
    proDlg.showModal();
  });

  // Strictly Separated Basic Gear vs Pro Gear!
  document.getElementById('btnBasicGear').addEventListener('click', () => {
    playClick();
    showBasicSettingsView('main');
    basicDlg.showModal();
  });
  document.getElementById('btnCloseBasicSettings').addEventListener('click', () => { playClick(); basicDlg.close(); });
  document.getElementById('btnBasicSetBack').addEventListener('click', () => { playClick(); showBasicSettingsView('main'); });
  document.getElementById('btnBasicOpenAdvanced').addEventListener('click', () => {
    playClick();
    showBasicSettingsView('advanced');
  });
  document.querySelectorAll('[data-basic-sub]').forEach(b => {
    b.addEventListener('click', () => { playClick(); showBasicSettingsView(b.dataset.basicSub); });
  });

  ['btnProGear', 'btnProGearCorner'].forEach(gid => {
    const el = document.getElementById(gid);
    if (el) {
      el.addEventListener('click', () => {
        playClick();
        if (state.pitchEditOpen) closePitchEditDock(false);
        showProSettingsView('main');
        proDlg.showModal();
      });
    }
  });
  document.getElementById('proLowHzBadge').addEventListener('click', () => {
    playClick();
    showProSettingsView('dsp');
    proDlg.showModal();
    showToast(t('toastLowHzLineTip'));
  });

  document.getElementById('sliderProStrobeAngle').addEventListener('input', (e) => {
    const nextDeg = Math.max(0, Math.min(360, Math.round((parseFloat(e.target.value) || 0) / 15) * 15));
    if (nextDeg !== state.maxStrobeDeg) {
      state.maxStrobeDeg = nextDeg;
      playClick(nextDeg === 75);
      syncUI();
    }
  });
  document.getElementById('sliderProLockRange').addEventListener('input', (e) => {
    const nextIdx = Math.max(0, Math.min(6, Math.round(parseFloat(e.target.value) || 0)));
    if (nextIdx !== state.proLockRangeIdx) {
      state.proLockRangeIdx = nextIdx;
      playClick(nextIdx === 0);
      syncUI();
    }
  });
  document.getElementById('sliderProPedalMaxH').addEventListener('input', (e) => {
    const nextH = Math.max(620, Math.min(920, Math.round((parseFloat(e.target.value) || 780) / 20) * 20));
    if (nextH !== state.proPedalMaxH) {
      state.proPedalMaxH = nextH;
      playClick(nextH === 780);
      syncUI();
      updateCanvasBackingFromHost(canvas.parentElement);
    }
  });
  document.getElementById('sliderProScrRatio').addEventListener('input', (e) => {
    const nextR = Math.max(0.50, Math.min(1.45, Math.round((parseFloat(e.target.value) || 0.75) * 20) / 20));
    if (Math.abs(nextR - state.proScreenRatio) > 0.001) {
      state.proScreenRatio = nextR;
      playClick(Math.abs(nextR - 0.75) < 0.01);
      syncUI();
      updateCanvasBackingFromHost(canvas.parentElement);
    }
  });
  document.getElementById('chkProStompBay').addEventListener('click', () => {
    playClick();
    state.showStompBay = !state.showStompBay;
    syncUI();
    updateCanvasBackingFromHost(canvas.parentElement);
  });
  document.getElementById('chkProGreenStr').addEventListener('click', () => {
    playClick();
    state.proGreenString = !state.proGreenString;
    lastTunedDomSig = '';
    syncUI();
  });
  document.querySelectorAll('[data-str-order]').forEach(b => {
    b.addEventListener('click', () => {
      playClick();
      setProStringOrder(b.dataset.strOrder);
      recalcPitch();
      syncUI();
    });
  });
  document.querySelectorAll('[data-strobe-bands]').forEach(b => {
    b.addEventListener('click', () => {
      playClick();
      state.proStrobeBands = b.dataset.strobeBands;
      syncUI();
    });
  });
  document.querySelectorAll('[data-add-dir]').forEach(b => {
    b.addEventListener('click', () => {
      playClick();
      state.addDirection = b.dataset.addDir;
      syncUI();
    });
  });
  document.querySelectorAll('[data-cent-prec]').forEach(b => {
    b.addEventListener('click', () => {
      if (b.dataset.centPrec === '0.01' && !isExternalLineProfileActive()) return;
      playClick();
      state.proCentPrecision = b.dataset.centPrec;
      state.proReadoutCent = state.displayCent;
      syncUI();
    });
  });
  document.getElementById('chkProCFMarkers').addEventListener('click', () => {
    playClick();
    state.showCFMarkers = !state.showCFMarkers;
    syncUI();
  });
  document.getElementById('chkProLowHzWarn').addEventListener('click', () => {
    playClick();
    state.showLowHzWarn = !state.showLowHzWarn;
    syncUI();
  });
  document.getElementById('btnCloseProSettings').addEventListener('click', () => { playClick(); proDlg.close(); });
  document.getElementById('btnProSetBack').addEventListener('click', () => { playClick(); showProSettingsView('main'); });
  document.getElementById('btnProOpenAdvanced').addEventListener('click', () => {
    playClick();
    showProSettingsView('advanced');
  });
  document.querySelectorAll('[data-pro-adv-tab]').forEach(b => {
    b.addEventListener('click', () => {
      playClick();
      setProAdvTab(b.dataset.proAdvTab);
    });
  });
  document.querySelectorAll('[data-pro-goto]').forEach(b => {
    b.addEventListener('click', () => { playClick(); showProSettingsView(b.dataset.proGoto); });
  });

  // Dismiss settings dialog on backdrop click (matching native sheet feel)
  [basicDlg, proDlg].forEach(dlg => {
    dlg.addEventListener('click', (e) => {
      if (e.target === dlg) dlg.close();
    });
  });

  // Basic Settings Controls
  document.querySelectorAll('[data-basic-model-btn]').forEach(btn => {
    btn.addEventListener('click', () => {
      playClick();
      state.basicModel = btn.dataset.basicModelBtn;
      syncUI();
    });
  });
  document.querySelectorAll('[data-basic-naming-btn]').forEach(btn => {
    btn.addEventListener('click', () => {
      playClick();
      state.basicNaming = btn.dataset.basicNamingBtn;
      syncUI();
    });
  });
  document.querySelectorAll('[data-basic-tol-btn]').forEach(btn => {
    btn.addEventListener('click', () => {
      playClick();
      state.basicLockPrecision = btn.dataset.basicTolBtn;
      syncUI();
    });
  });
  document.querySelectorAll('[data-basic-acc]').forEach(btn => {
    btn.addEventListener('click', () => {
      playClick();
      state.basicAccMode = btn.dataset.basicAcc;
      syncUI();
    });
  });
  document.getElementById('chkBasicStrobe').addEventListener('click', () => {
    if (state.basicModel === 'clip-lcd') return;
    playClick();
    state.basicStrobe = !state.basicStrobe;
    syncUI();
  });
  document.getElementById('chkBasicNeedleSnap').addEventListener('click', () => {
    playClick();
    state.basicNeedleSnap = !state.basicNeedleSnap;
    syncUI();
  });
  document.getElementById('chkBasicIdleNeedle').addEventListener('click', () => {
    playClick();
    state.basicIdleNeedle = !state.basicIdleNeedle;
    syncUI();
  });
  document.getElementById('chkBasicGreenStr').addEventListener('click', () => {
    playClick();
    state.basicGreenString = !state.basicGreenString;
    lastTunedDomSig = '';
    syncUI();
  });
  document.getElementById('chkBasicStrNum').addEventListener('click', () => {
    playClick();
    state.basicShowStrNum = !state.basicShowStrNum;
    syncUI();
  });
  document.getElementById('chkBasicOctave').addEventListener('click', () => {
    playClick();
    state.basicShowOctave = !state.basicShowOctave;
    syncUI();
  });

  ['chkBasicClick', 'chkProClick'].forEach(id => {
    document.getElementById(id).addEventListener('click', () => {
      state.clickSound = !state.clickSound;
      if (state.clickSound) playClick(true);
      syncUI();
    });
  });
  ['chkBasicTestBar', 'chkProTestBar'].forEach(id => {
    document.getElementById(id).addEventListener('click', () => {
      playClick();
      state.showTestBar = !state.showTestBar;
      syncUI();
    });
  });

  function onVolumeChange(v) {
    const rounded = Math.round(v);
    state.volume = rounded;
    if (rounded > 0) {
      state.muted = false;
      state.prevVolume = rounded;
    } else {
      state.muted = true;
    }
    updateDronePitch();
    syncUI();
  }
  function toggleMuteState() {
    if (state.muted || state.volume <= 0) {
      state.muted = false;
      if (state.volume <= 0) state.volume = state.prevVolume || 60;
      updateDronePitch();
      playClick(true);
    } else {
      state.prevVolume = state.volume;
      state.muted = true;
      updateDronePitch();
    }
    syncUI();
  }
  ['btnBasicMute', 'btnProMute', 'btnProDeckMute'].forEach(id => {
    document.getElementById(id).addEventListener('click', toggleMuteState);
  });
  ['sliderBasicVol', 'sliderProVol', 'sliderProDeckVol'].forEach(id => {
    const el = document.getElementById(id);
    el.addEventListener('input', () => onVolumeChange(parseFloat(el.value)));
  });



  document.querySelectorAll('[data-bg-btn]').forEach(btn => {
    btn.addEventListener('click', () => {
      playClick();
      const nextBg = btn.dataset.bgBtn;
      state.background = nextBg;
      state.backgroundUserSet = true;
      // Auto-select Colorful Light LCD in bright backdrops unless user manually picked a screen theme
      if (!state.screenUserSet) {
        state.screenTheme = (nextBg === 'light' || nextBg === 'mid-light') ? 'lightcolor' : 'cyan';
      }
      syncUI();
    });
  });
  document.querySelectorAll('[data-scr-btn]').forEach(btn => {
    btn.addEventListener('click', () => {
      playClick();
      state.screenTheme = btn.dataset.scrBtn;
      state.screenUserSet = true;
      syncUI();
    });
  });
  document.querySelectorAll('[data-body-btn]').forEach(btn => {
    btn.addEventListener('click', () => { playClick(); state.bodyColor = btn.dataset.bodyBtn; syncUI(); });
  });

  // Pro Notation + Mutual Exclusion
  document.querySelectorAll('[data-naming]').forEach(b => b.addEventListener('click', () => { playClick(); state.naming = b.dataset.naming; syncUI(); }));
  document.querySelectorAll('[data-acc]').forEach(b => b.addEventListener('click', () => {
    playClick();
    state.accMode = b.dataset.acc;
    enforceStateInvariants();
    syncUI();
  }));
  document.querySelectorAll('[data-white]').forEach(b => b.addEventListener('click', () => {
    if (b.disabled) return;
    playClick();
    state.whiteMode = b.dataset.white;
    syncUI();
  }));

  // Pro DSP (1Hz Coarse + 0.0~0.9Hz Fine + Direct Numeric Input + Noise Gate Detent)
  document.querySelectorAll('[data-a4-preset]').forEach(b => {
    b.addEventListener('click', () => { playClick(true); setProA4(parseFloat(b.dataset.a4Preset)); });
  });

  document.getElementById('sliderProA4').addEventListener('input', (e) => {
    const nextCoarse = Math.max(390, Math.min(490, parseInt(e.target.value, 10) || 440));
    const curFine = Math.round(state.proA4 * 10) % 10;
    const nextVal = nextCoarse >= 490 ? 490.0 : (nextCoarse + curFine * 0.1);
    playClick(nextCoarse === 440);
    setProA4(nextVal);
  });

  document.getElementById('sliderProA4Fine').addEventListener('input', (e) => {
    const fineD = Math.max(0, Math.min(9, parseInt(e.target.value, 10) || 0));
    const curCoarse = Math.min(489, Math.floor(Math.round(state.proA4 * 10) / 10));
    playClick(fineD === 0);
    setProA4(curCoarse + fineD * 0.1);
  });

  const directA4El = document.getElementById('inputProA4Direct');
  directA4El.addEventListener('change', () => {
    const parsed = directA4El.valueAsNumber;
    if (Number.isFinite(parsed)) {
      playClick(true);
      setProA4(parsed);
    }
    directA4El.value = state.proA4.toFixed(1);
  });
  directA4El.addEventListener('keydown', (e) => {
    if (e.key === 'Enter') {
      e.preventDefault();
      directA4El.blur();
    }
  });

  // Wind Instruments Transposition & Just 3rd Marks
  document.querySelectorAll('[data-transpose]').forEach(b => {
    b.addEventListener('click', () => {
      playClick(true);
      const prevSemi = TRANSPOSE_SEMI[state.proTranspose] || 0;
      const nextKey = b.dataset.transpose;
      const nextSemi = TRANSPOSE_SEMI[nextKey] || 0;
      // Preserve displayed written note in Chromatic mode when changing transposition key
      const info = getActivePresetInfo();
      if (info.strings.length === 0) {
        const curWritten = state.detectedMidi - prevSemi;
        state.detectedMidi = curWritten + nextSemi;
      }
      state.proTranspose = nextKey;
      recalcPitch();
      syncUI();
    });
  });

  document.querySelectorAll('[data-aux-scale]').forEach(b => {
    b.addEventListener('click', () => {
      playClick();
      state.proAuxScaleMode = b.dataset.auxScale;
      syncUI();
    });
  });

  document.getElementById('chkJustThirds').addEventListener('click', () => {
    if (state.proAuxScaleMode === 'off') return;
    playClick();
    state.justThirdMarks = !state.justThirdMarks;
    syncUI();
  });

  document.querySelectorAll('[data-audio-route]').forEach(b => {
    b.addEventListener('click', () => {
      const targetRoute = b.dataset.audioRoute;
      if (targetRoute === 'external' && !state.externalInputConnected) return;
      playClick(true);
      applyAudioInputRouteChoice(targetRoute, false, true);
    });
  });

  document.querySelectorAll('[data-noise-supp]').forEach(b => {
    b.addEventListener('click', () => {
      if (isExternalLineProfileActive()) return;
      playClick();
      state.noiseSuppression = (b.dataset.noiseSupp === 'strong') ? 'strong' : 'standard';
      syncUI();
    });
  });

  document.querySelectorAll('[data-input-prof]').forEach(b => {
    b.addEventListener('click', () => {
      playClick();
      state.inputProfile = b.dataset.inputProf;
      syncUI();
    });
  });

  document.getElementById('btnExtUseExternal').addEventListener('click', () => {
    playClick(true);
    applyAudioInputRouteChoice('external', true, true);
  });
  document.getElementById('btnExtKeepBuiltin').addEventListener('click', () => {
    playClick();
    applyAudioInputRouteChoice('builtin', true, false);
  });
  document.getElementById('btnCloseExtAudioDlg').addEventListener('click', () => {
    playClick();
    extAudioDlg.close();
  });

  document.getElementById('btnConfirmActionCancel').addEventListener('click', () => {
    playClick();
    closeConfirmActionDialog();
  });
  document.getElementById('btnCloseConfirmActionDlg').addEventListener('click', () => {
    playClick();
    closeConfirmActionDialog();
  });
  document.getElementById('btnConfirmActionExec').addEventListener('click', () => {
    playClick(true);
    const fn = pendingConfirmCallback;
    closeConfirmActionDialog();
    if (typeof fn === 'function') fn();
  });
  if (confirmActionDlg) {
    confirmActionDlg.addEventListener('click', (e) => {
      if (e.target === confirmActionDlg) closeConfirmActionDialog();
    });
    confirmActionDlg.addEventListener('close', () => {
      pendingConfirmCallback = null;
      syncNativeBridgeAll();
    });
  }

  bindDetentSlider(document.getElementById('sliderNoiseGate'), -66, 1, (v) => {
    state.noiseGateDb = Math.round(v);
    syncUI();
  });

  function executeResetBasicSettings() {
    state.basicModel = 'smart';
    state.basicNaming = 'english';
    state.basicAccMode = 'auto';
    state.basicLockPrecision = 'normal';
    state.basicNeedleSnap = true;
    state.basicIdleNeedle = false;
    state.basicGreenString = true;
    state.basicStrobe = false;
    state.basicShowOctave = false;
    state.basicShowStrNum = false;
    state.clickSound = true;
    state.audioInputRoute = 'builtin';
    state.inputProfile = 'mic';
    state.responseByRoute = { builtin: 'standard', external: 'standard' };
    state.rememberedExtDevices = {};
    state.volume = 60;
    state.muted = false;
    state.prevVolume = 60;
    state.background = 'dark';
    state.backgroundUserSet = true;
    state.tunedStringsByPreset = {};
    lastTunedDomSig = '';
    recalcPitch();
    syncUI();
    basicDlg.close();
    showToast(t('toastBasicReset'));
  }

  function executeResetProSettings() {
    state.showChromaticBar = false;
    state.autoString = true;
    state.chromaticOctave = 4;
    state.proA4 = 440.0;
    state.naming = 'english';
    const all = getAllProInstruments();
    const curInst = all.find(i => i.id === state.proInstId) || PRO_INSTRUMENTS[0];
    const curTu = curInst.tunings.find(x => x.id === state.proTuningId) || curInst.tunings[0];
    syncNotationFromProTuning(curTu, curInst);
    state.proTranspose = 'C';
    state.proAuxScaleMode = 'off';
    state.justThirdMarks = false;
    state.noiseGateDb = -66;
    state.bodyColor = 'black';
    state.screenUserSet = false;
    state.screenTheme = (state.background === 'light' || state.background === 'mid-light') ? 'lightcolor' : 'cyan';
    state.volume = 60;
    state.muted = false;
    state.prevVolume = 60;
    state.audioInputRoute = 'builtin';
    state.inputProfile = 'mic';
    state.noiseSuppression = 'standard';
    state.responseByRoute = { builtin: 'standard', external: 'standard' };
    state.rememberedExtDevices = {};
    state.maxStrobeDeg = 75;
    state.proLockRangeIdx = 0;
    state.proGreenString = false;
    state.proPedalMaxH = 780;
    state.proScreenRatio = 0.75;
    state.proStrobeBands = '4band';
    state.showStompBay = true;
    state.tunerMuted = false;
    setProStringOrder('lowFirst');
    state.addDirection = 'low';
    state.proCentPrecision = '0.1';
    state.showLowHzWarn = true;
    state.clickSound = true;
    state.showTestBar = false;
    state.tunedStringsByPreset = {};
    lastTunedDomSig = '';
    recalcPitch();
    updateDronePitch();
    syncUI();
    updateCanvasBackingFromHost(canvas.parentElement);
    proDlg.close();
    showToast(t('toastProReset'));
  }

  // Reset Basic vs Reset Pro (now gated behind confirmation dialog)
  document.getElementById('btnResetBasic').addEventListener('click', () => {
    playClick();
    openConfirmActionDialog({
      title: t('dlgConfirmResetBasicTitle'),
      message: t('dlgConfirmResetBasicMsg'),
      confirmLabel: t('btnConfirmResetAction'),
      onConfirm: executeResetBasicSettings
    });
  });
  document.getElementById('btnResetPro').addEventListener('click', () => {
    playClick();
    openConfirmActionDialog({
      title: t('dlgConfirmResetProTitle'),
      message: t('dlgConfirmResetProMsg'),
      confirmLabel: t('btnConfirmResetAction'),
      onConfirm: executeResetProSettings
    });
  });

  // Pro Preset Dialog (P-C3 + A-1 Done/Cancel + Decoupled Tab Browsing + Custom-Tab Reset)
  document.getElementById('btnProPresetCancel').addEventListener('click', () => {
    playClick();
    state.dlgConfirmReset = false;
    proPresetDialog.close();
  });
  document.getElementById('btnProPresetDone').addEventListener('click', () => {
    playClick(true);
    const all = getAllProInstruments();
    const inst = all.find(i => i.id === state.dlgDraftInstId) || all[0];
    const tu = inst.tunings.find(x => x.id === state.dlgDraftTuningId) || inst.tunings[0];
    if (inst.id !== state.proInstId || tu.id !== state.proTuningId) {
      applyProSelection(inst, tu);
    }
    state.dlgConfirmReset = false;
    proPresetDialog.close();
  });
  proPresetDialog.addEventListener('close', () => {
    if (proPresetDialog.open) return;
    state.savingFromFreeCustom = false;
    state.dlgConfirmReset = false;
  });
  function cancelBuilderOrCloseIfFromFree() {
    if (state.savingFromFreeCustom) {
      state.savingFromFreeCustom = false;
      proPresetDialog.close();
    } else {
      switchProPresetSubView('browser');
    }
  }
  document.getElementById('btnProSaveFreeCustom').addEventListener('click', () => {
    const info = getActivePresetInfo();
    if (!info.isFreeCustom || !info.strings.length) return;
    playClick(true);
    if (state.pitchEditOpen) closePitchEditDock(false);
    const sortedHighNumToLow = info.strings.slice().sort((a, b) => b.num - a.num).map((st, idx, arr) => ({
      num: arr.length - idx,
      midi: st.midi,
      centsOffset: st.centsOffset || 0,
      alias: st.alias || ''
    }));
    const cnt = sortedHighNumToLow.length;
    state.savingFromFreeCustom = true;
    switchProPresetSubView('builder', null, {
      defaultName: t('defaultFreeCustomName', { count: cnt }),
      notationCode: encodeNotationCode({ acc: state.accMode, white: state.whiteMode }),
      strings: sortedHighNumToLow
    });
    proPresetDialog.showModal();
    requestAnimationFrame(() => {
      const inp = document.getElementById('inputCustomName');
      if (inp) { inp.focus(); inp.select(); }
    });
  });
  document.getElementById('btnCloseProPresetBuilder').addEventListener('click', () => {
    playClick();
    cancelBuilderOrCloseIfFromFree();
  });
  document.getElementById('btnPresetBuilderBack').addEventListener('click', () => {
    playClick();
    cancelBuilderOrCloseIfFromFree();
  });

  document.querySelectorAll('#proCatTabs [data-pro-cat]').forEach(b => {
    b.addEventListener('click', () => {
      playClick();
      state.dlgBrowseCat = b.dataset.proCat;
      state.dlgConfirmReset = false;
      renderProPresetDialog();
    });
  });

  document.getElementById('btnStartNewCustom').addEventListener('click', () => {
    playClick();
    state.dlgConfirmReset = false;
    switchProPresetSubView('builder', null);
  });
  document.getElementById('btnCancelCustomBuilder').addEventListener('click', () => {
    playClick();
    cancelBuilderOrCloseIfFromFree();
  });

  function executeResetCustomPresets() {
    state.customPresets = getDefaultCustomSeeds();
    state.dlgConfirmReset = false;
    try { window.localStorage.setItem(CUSTOM_KEY, JSON.stringify(state.customPresets)); } catch (e) {}
    const all = getAllProInstruments();
    if (state.proCategory === 'custom' && !all.some(i => i.id === state.proInstId)) {
      const seed0 = all.find(i => i.cat === 'custom') || PRO_INSTRUMENTS[1];
      applyProSelection(seed0, seed0.tunings[0]);
    }
    if (state.dlgDraftCat === 'custom' && !all.some(i => i.id === state.dlgDraftInstId)) {
      const seed0 = all.find(i => i.cat === 'custom');
      if (seed0) {
        state.dlgDraftInstId = seed0.id;
        state.dlgDraftTuningId = seed0.tunings[0].id;
      }
    }
    state.dlgBrowseCat = 'custom';
    renderProPresetDialog();
    syncUI();
    showToast(t('toastCustomsReset'));
  }

  document.getElementById('btnAskResetCustoms').addEventListener('click', () => {
    playClick();
    openConfirmActionDialog({
      title: t('dlgConfirmResetCustomsTitle'),
      message: t('dlgConfirmResetCustomsMsg'),
      confirmLabel: t('btnConfirmResetAction'),
      onConfirm: executeResetCustomPresets
    });
  });
  document.getElementById('btnCancelResetCustoms').addEventListener('click', () => {
    playClick();
    state.dlgConfirmReset = false;
    renderProPresetDialog();
  });
  document.getElementById('btnConfirmResetCustoms').addEventListener('click', () => {
    playClick(true);
    executeResetCustomPresets();
  });

  document.getElementById('selectCustomNotation').addEventListener('change', () => {
    renderCustomStringsEditor();
  });

  document.getElementById('btnAddCustomStr').addEventListener('click', () => {
    if (state.draftStrings.length >= 49) return;
    const last = state.draftStrings[state.draftStrings.length - 1];
    state.draftStrings.push({ num: 1, midi: Math.min(96, (last ? last.midi : 55) + 5), centsOffset: 0, alias: '' });
    renderCustomStringsEditor();
  });

  document.getElementById('btnApplyCustomJson').addEventListener('click', () => {
    const raw = document.getElementById('inputCustomJson').value.trim();
    if (!raw) return;
    try {
      const p = JSON.parse(raw);
      if (!Array.isArray(p.strings) || !p.strings.length) throw new Error('bad');
      const draftStrings = p.strings.slice(0, 49).map((s, i, a) => ({
        num: a.length - i,
        midi: Math.max(12, Math.min(108, parseInt(s.midi, 10) || 60)),
        centsOffset: Math.max(-50, Math.min(50, parseFloat(s.centsOffset) || 0)),
        alias: s.alias ? String(s.alias).slice(0, 6) : ''
      }));
      document.getElementById('inputCustomName').value = String(p.name || 'Custom').slice(0, 36);
      if (typeof p.notation === 'string') {
        document.getElementById('selectCustomNotation').value = encodeNotationCode(decodeNotationCode(p.notation));
      } else if (p.notation && typeof p.notation === 'object') {
        document.getElementById('selectCustomNotation').value = encodeNotationCode(p.notation);
      }
      state.draftStrings = draftStrings;
      renderCustomStringsEditor();
      showToast(t('toastJsonLoaded'));
    } catch (e) {
      showToast(t('toastInvalidJson'));
    }
  });

  document.getElementById('btnSaveCustomBuilder').addEventListener('click', () => {
    playClick(true);
    const name = document.getElementById('inputCustomName').value.trim() || t('defaultCustomFallbackName');
    const notation = decodeNotationCode(document.getElementById('selectCustomNotation').value);
    const id = state.editingCustomId || ('custom_' + Date.now());
    const existingObj = state.customPresets.find(x => x.id === id);
    const keepSym = existingObj && existingObj.layout === 'kalimba_sym' && state.draftStrings.length === existingObj.strings.length;
    const wasFromFree = Boolean(state.savingFromFreeCustom);
    const item = {
      id,
      name,
      cfMarkers: existingObj ? Boolean(existingObj.cfMarkers) : (wasFromFree ? Boolean(state.showCFMarkers) : false),
      notation,
      layout: keepSym ? 'kalimba_sym' : undefined,
      strings: state.draftStrings.map((s, i, arr) => ({
        num: keepSym ? s.num : (arr.length - i),
        midi: s.midi,
        centsOffset: s.centsOffset || 0,
        alias: s.alias || ''
      }))
    };
    const ex = state.customPresets.findIndex(x => x.id === id);
    if (ex >= 0) state.customPresets[ex] = item;
    else state.customPresets.push(item);

    try { window.localStorage.setItem(CUSTOM_KEY, JSON.stringify(state.customPresets)); } catch (e) {}
    state.dlgBrowseCat = 'custom';
    state.dlgDraftCat = 'custom';
    state.dlgDraftInstId = id;
    state.dlgDraftTuningId = id + '_t';
    if (wasFromFree) {
      state.savingFromFreeCustom = false;
      const savedInst = getAllProInstruments().find(i => i.id === id);
      if (savedInst) applyProSelection(savedInst, savedInst.tunings[0]);
      proPresetDialog.close();
      showToast(t('toastSavedAppliedCustom', { name }));
      return;
    }
    if (state.proInstId === id) {
      const savedInst = getAllProInstruments().find(i => i.id === id);
      if (savedInst) applyProSelection(savedInst, savedInst.tunings[0]);
    } else {
      syncUI();
    }
    switchProPresetSubView('browser');
    renderProPresetDialog();
    showToast(t('toastSavedCustom', { name }));
  });

  // Model 90 Non-Closing External Language Dialog & Standalone External Help Dialog
  const languageDlg = document.getElementById('languageDialog');
  const helpDlg = document.getElementById('helpDialog');
  const chkShowLangEng = document.getElementById('chkShowLangEnglish');

  function syncLanguageDialogUI() {
    chkShowLangEng.checked = Boolean(state.showLangInEnglish);
    languageDlg.querySelectorAll('[data-language]').forEach(btn => {
      const code = btn.dataset.language;
      const hasPack = Boolean(LOCALES[code]);
      btn.disabled = !hasPack;
      const active = (state.lang === code);
      btn.setAttribute('aria-pressed', String(active));
      btn.setAttribute('aria-current', String(active));
      btn.textContent = state.showLangInEnglish
        ? (btn.dataset.english || btn.textContent)
        : (btn.dataset.native || btn.textContent);
    });
  }

  function openExternalLanguageDialog() {
    playClick();
    syncLanguageDialogUI();
    languageDlg.showModal();
  }

  const aboutDlg = document.getElementById('aboutDialog');
  state.aboutSubView = 'main';

  function renderExternalHelpDialog() {
    document.getElementById('helpDialogTitle').textContent = t('btnHelp');
    document.getElementById('btnCloseHelpDlg').setAttribute('aria-label', t('ariaClose'));
    renderUnifiedHelpContent(document.getElementById('helpDialogBody'));
  }

  function openExternalHelpDialog() {
    playClick();
    renderExternalHelpDialog();
    helpDlg.showModal();
  }

  function showAboutView(subView) {
    const v = ['history', 'privacy'].includes(subView) ? subView : 'main';
    state.aboutSubView = v;
    aboutDlg.dataset.subview = v;
    document.getElementById('aboutMainView').hidden = (v !== 'main');
    document.getElementById('aboutHistoryView').hidden = (v !== 'history');
    document.getElementById('aboutPrivacyView').hidden = (v !== 'privacy');
    document.getElementById('aboutDialogBody').scrollTop = 0;

    const backBtn = document.getElementById('btnAboutBack');
    backBtn.hidden = (v === 'main');
    backBtn.setAttribute('aria-label', t('ariaBackToAbout'));
    backBtn.title = t('ariaBack');
    document.getElementById('btnCloseAboutDlg').setAttribute('aria-label', t('ariaClose'));

    const titles = {
      main: t('aboutAppFullTitle'),
      history: t('aboutHistoryTitle'),
      privacy: t('aboutPrivacyTitle')
    };
    document.getElementById('aboutDialogTitle').textContent = titles[v];
    document.getElementById('aboutLeadDesc').textContent = t('aboutLeadDesc');
    document.getElementById('aboutSubDesc').textContent = t('aboutSubDesc');
    document.getElementById('lblBtnVersionHistory').textContent = t('aboutHistoryTitle');
    document.getElementById('lblBtnPrivacyPolicy').textContent = t('aboutPrivacyTitle');
    document.getElementById('lblPrivacyBody').textContent = t('aboutPrivacyBody');
  }

  function openExternalAboutDialog() {
    playClick();
    showAboutView('main');
    aboutDlg.showModal();
  }

  ['btnBasicExtLang', 'btnProExtLang'].forEach(id => {
    document.getElementById(id).addEventListener('click', openExternalLanguageDialog);
  });
  ['btnBasicExtHelp', 'btnProExtHelp'].forEach(id => {
    document.getElementById(id).addEventListener('click', openExternalHelpDialog);
  });
  ['btnBasicExtAbout', 'btnProExtAbout'].forEach(id => {
    document.getElementById(id).addEventListener('click', openExternalAboutDialog);
  });

  document.getElementById('btnOpenVersionHistory').addEventListener('click', () => {
    playClick();
    showAboutView('history');
  });
  document.getElementById('btnOpenPrivacyPolicy').addEventListener('click', () => {
    playClick();
    showAboutView('privacy');
  });
  document.getElementById('btnAboutBack').addEventListener('click', () => {
    playClick();
    showAboutView('main');
  });
  document.getElementById('btnCloseAboutDlg').addEventListener('click', () => {
    playClick();
    aboutDlg.close();
  });
  aboutDlg.addEventListener('cancel', (ev) => {
    if (state.aboutSubView !== 'main') {
      ev.preventDefault();
      showAboutView('main');
    }
  });

  chkShowLangEng.addEventListener('change', () => {
    playClick();
    state.showLangInEnglish = Boolean(chkShowLangEng.checked);
    syncLanguageDialogUI();
    saveState();
  });

  languageDlg.querySelectorAll('[data-language]').forEach(btn => {
    btn.addEventListener('click', () => {
      const code = btn.dataset.language;
      if (!LOCALES[code]) return;
      playClick(true);
      state.lang = code;
      state.langUserSet = true;
      syncUI();
      syncLanguageDialogUI();
      if (helpDlg.open) renderExternalHelpDialog();
      if (aboutDlg.open) showAboutView(state.aboutSubView || 'main');
      if (extAudioDlg.open) renderExternalAudioPrompt();
      if (basicDlg.open) showBasicSettingsView(state.basicSubView || 'main');
      if (proDlg.open) showProSettingsView(state.proSubView || 'main');
      if (proPresetDialog.open) renderProPresetDialog();
    });
  });

  document.getElementById('btnCloseLanguageDlg').addEventListener('click', () => { playClick(); languageDlg.close(); });
  document.getElementById('btnCloseHelpDlg').addEventListener('click', () => { playClick(); helpDlg.close(); });

  [basicDlg, proDlg, proPresetDialog, languageDlg, helpDlg, aboutDlg, extAudioDlg].forEach(dlg => {
    dlg.addEventListener('click', (e) => {
      if (e.target === dlg) {
        state.dlgConfirmReset = false;
        dlg.close();
      }
    });
  });

  // Test Sound Bar
  document.getElementById('btnSourceSim').addEventListener('click', () => toggleLiveMic(false));
  document.getElementById('btnSourceMic').addEventListener('click', () => toggleLiveMic(true));
  document.getElementById('btnSimPluck').addEventListener('click', () => {
    if (state.tuneMode === 'POLY') {
      state.tuneMode = 'MONO';
      state.resolvedMode = 'MONO';
      recalcPitch();
      syncUI();
    } else {
      recalcPitch();
    }
    playPluck(state.detectedFreq);
  });
  document.getElementById('btnSimStrum').addEventListener('click', () => {
    const info = getActivePresetInfo();
    if (!info.polyAllowed) return;
    state.tuneMode = 'POLY';
    state.resolvedMode = 'POLY';
    state.autoString = true;
    state.polyCents = info.strings.map((_, idx) => idx === state.selectedStrIdx ? state.simCent : Math.round((Math.random() * 18 - 9) * 10) / 10);
    const a4 = getEffectiveA4();
    info.strings.forEach((s, i) => {
      const sh = getStringSemitoneShift(info.presetKey, i);
      setTimeout(() => playPluck(midiToFreq(s.midi + sh, a4, state.polyCents[i])), i * 40);
    });
    syncUI();
  });
  document.getElementById('btnSimZero').addEventListener('click', () => {
    clearInterval(state.autoZeroTimer);
    state.autoZeroTimer = setInterval(() => {
      const zeroEps = (state.appMode === 'pro' && state.proCentPrecision === '0.01') ? 0.004 : 0.08;
      const settleCent = value => Math.abs(value * 0.7) < zeroEps ? 0 : value * 0.7;
      state.simCent = settleCent(state.simCent);
      state.polyCents = state.polyCents.map(settleCent);
      if (state.simCent === 0 && state.polyCents.every(v => v === 0)) {
        clearInterval(state.autoZeroTimer);
        state.autoZeroTimer = null;
        playPluck(state.targetFreq);
      }
      recalcPitch();
      syncUI();
    }, 38);
  });
  bindDetentSlider(document.getElementById('sliderSimCent'), 0, () => (state.appMode === 'pro' && state.proCentPrecision === '0.01') ? 0.12 : 0.9, (v) => {
    state.simCent = v;
    if (state.polyCents[state.selectedStrIdx] !== undefined) state.polyCents[state.selectedStrIdx] = v;
    recalcPitch();
    syncUI();
  });

  // Direct Horizontal Drag on #tunerCanvas
  let canvasDrag = null;
  canvas.addEventListener('pointerdown', (e) => {
    if (!e.isPrimary || e.button !== 0 || canvasDrag) return;
    const info = getActivePresetInfo();
    if (state.resolvedMode === 'POLY' && info.polyAllowed && info.strings.length > 0) {
      const rect = canvas.getBoundingClientRect();
      const { W } = syncCanvasSize();
      const padX = getPolyLanePadding(W);
      const scaleX = rect.width > 0 ? (W / rect.width) : 1;
      const x = (e.clientX - rect.left) * scaleX;
      const span = Math.max(1, W - padX * 2);
      const idx = Math.floor(((x - padX) / span) * info.strings.length);
      if (idx >= 0 && idx < info.strings.length) {
        playClick(true);
        state.selectedStrIdx = idx;
        state.autoString = false;
        state.simCent = state.polyCents[idx] || 0;
        state.tuneMode = 'MONO';
        state.resolvedMode = 'MONO';
        recalcPitch();
        playPluck(state.detectedFreq);
        syncUI();
      }
      return;
    }
    if (state.inputSource !== 'sim') return;
    canvas.setPointerCapture(e.pointerId);
    canvasDrag = { pointerId: e.pointerId, startX: e.clientX, startCent: state.simCent, moved: false };
  });
  canvas.addEventListener('pointermove', (e) => {
    if (!canvasDrag || canvasDrag.pointerId !== e.pointerId) return;
    const dx = e.clientX - canvasDrag.startX;
    if (Math.abs(dx) > 3) canvasDrag.moved = true;
    if (canvasDrag.moved) {
      const isProHund = (state.appMode === 'pro' && state.proCentPrecision === '0.01');
      let next = Math.max(-48, Math.min(48, canvasDrag.startCent + dx * (isProHund ? 0.08 : 0.22)));
      if (Math.abs(next) < (isProHund ? 0.12 : 0.8)) next = 0;
      state.simCent = isProHund ? (Math.round(next * 100) / 100) : (Math.round(next * 10) / 10);
      recalcPitch();
      if (state.showTestBar) {
        document.getElementById('sliderSimCent').value = String(state.simCent);
        const cVal = Math.abs(state.simCent) < (isProHund ? 0.005 : 0.05) ? 0 : state.simCent;
        document.getElementById('simCentReadout').textContent = `${cVal > 0 ? '+' : ''}${cVal.toFixed(isProHund ? 2 : 1)}¢`;
      }
    }
  });
  function finishCanvasPointer(e) {
    if (!canvasDrag || canvasDrag.pointerId !== e.pointerId) return;
    if (e.type === 'pointerup' && !canvasDrag.moved && state.inputSource === 'sim') {
      playPluck(state.detectedFreq);
    }
    canvasDrag = null;
  }

  canvas.addEventListener('pointerup', finishCanvasPointer);
  canvas.addEventListener('pointercancel', finishCanvasPointer);
  canvas.addEventListener('lostpointercapture', finishCanvasPointer);

  // Hardware Back Intercept
  window.__tuner110HandleBack = function () {
    if (confirmActionDlg && confirmActionDlg.open) {
      closeConfirmActionDialog();
      return true;
    }
    if (extAudioDlg.open) {
      extAudioDlg.close();
      return true;
    }
    if (languageDlg.open) {
      languageDlg.close();
      return true;
    }
    if (helpDlg.open) {
      helpDlg.close();
      return true;
    }
    if (aboutDlg.open) {
      if (state.aboutSubView !== 'main') {
        showAboutView('main');
        return true;
      }
      aboutDlg.close();
      return true;
    }
    if (proPresetDialog.open) {
      if (!document.getElementById('presetBuilderView').hidden) {
        cancelBuilderOrCloseIfFromFree();
        return true;
      }
      state.dlgConfirmReset = false;
      proPresetDialog.close();
      return true;
    }
    if (basicDlg.open) {
      if (state.basicSubView !== 'main') {
        showBasicSettingsView('main');
        return true;
      }
      basicDlg.close();
      return true;
    }
    if (proDlg.open) {
      if (state.proSubView !== 'main') {
        showProSettingsView('main');
        return true;
      }
      proDlg.close();
      return true;
    }
    if (state.pitchEditOpen) {
      closePitchEditDock();
      return true;
    }
    if (state.chrOctPopOpen) {
      state.chrOctPopOpen = false;
      syncUI();
      return true;
    }
    if (!basicPop.hidden) {
      setBasicPresetMenuOpen(false);
      return true;
    }
    return false;
  };

  // Keep Android hardware back intercept synced whenever any <dialog> opens or closes
  const dlgObserver = new MutationObserver(() => syncNativeBridgeAll());
  document.querySelectorAll('dialog').forEach(d => {
    dlgObserver.observe(d, { attributes: true, attributeFilter: ['open'] });
  });
  if (!state.backgroundUserSet && window.AndroidBridge && typeof window.AndroidBridge.isSystemDarkMode === 'function') {
    try {
      state.background = window.AndroidBridge.isSystemDarkMode() ? 'dark' : 'light';
    } catch (e) {}
  }

  // Boot
  const bootPreset = getActivePresetInfo();
  if (state.appMode === 'pro' && bootPreset.strings.length === 0) {
    const transSemi = getActiveTranspositionSemi(bootPreset);
    state.detectedMidi = getConcertMidiInOctave(state.chromaticOctave, state.detectedMidi, transSemi);
  }
  recalcPitch();
  syncUI();
  if (hasNativeTunerBridge()) {
    toggleLiveMic(true, true);
  }
  syncProElasticLayout();
  rootEl.dataset.appReady = 'true';
  updateCanvasBackingFromHost(canvas.parentElement);
  window.addEventListener('resize', () => {
    syncProElasticLayout();
    if (state.appMode === 'pro') renderHeadstockOrProStrings();
    else syncBasicResponsiveScale();
    updateCanvasBackingFromHost(canvas.parentElement);
  });
  requestAnimationFrame(renderFrame);

})();
