/* Tuner 110 — Instrument Presets, Tunings, Stencil Icons & Note Systems */
(function () {
  'use strict';

  // 2. Presets (Basic 5 + Pro Comprehensive Library)
  // ======================================================================
  const BASIC_PRESETS = [
    { id: 'basic_chromatic', nameKo: '크로매틱', nameEn: 'Chromatic', popKo: '크로매틱', popEn: 'Chromatic', lcdMode: 'CHROMATIC', headstock: 'none', polyAllowed: false, strings: [] },
    {
      id: 'basic_gtr_3x3', nameKo: '기타', nameEn: 'Guitar', popKo: '기타 1', popEn: 'Guitar 1', lcdMode: 'GUITAR', headstock: 'gtr_3x3', polyAllowed: true,
      strings: [{ num: 6, midi: 40 }, { num: 5, midi: 45 }, { num: 4, midi: 50 }, { num: 3, midi: 55 }, { num: 2, midi: 59 }, { num: 1, midi: 64 }]
    },
    {
      id: 'basic_gtr_6l', nameKo: '기타', nameEn: 'Guitar', popKo: '기타 2', popEn: 'Guitar 2', lcdMode: 'GUITAR', headstock: 'gtr_6l', polyAllowed: true,
      strings: [{ num: 6, midi: 40 }, { num: 5, midi: 45 }, { num: 4, midi: 50 }, { num: 3, midi: 55 }, { num: 2, midi: 59 }, { num: 1, midi: 64 }]
    },
    {
      id: 'basic_bass_4l', nameKo: '베이스', nameEn: 'Bass', popKo: '베이스', popEn: 'Bass', lcdMode: 'BASS', headstock: 'bass_4l', polyAllowed: true,
      strings: [{ num: 4, midi: 28 }, { num: 3, midi: 33 }, { num: 2, midi: 38 }, { num: 1, midi: 43 }]
    },
    {
      id: 'basic_uke_2x2', nameKo: '우쿨렐레', nameEn: 'Ukulele', popKo: '우쿨렐레', popEn: 'Ukulele', lcdMode: 'UKULELE', headstock: 'uke_2x2', polyAllowed: true,
      strings: [{ num: 4, midi: 67 }, { num: 3, midi: 60 }, { num: 2, midi: 64 }, { num: 1, midi: 69 }]
    }
  ];

  function buildPrecisionGearPath10() {
    let d = '';
    const teeth = 10, rOuter = 27.0, rRoot = 22.2, step = (Math.PI * 2) / teeth;
    for (let i = 0; i < teeth; i++) {
      const c = i * step - Math.PI / 2;
      const pts = [
        [32 + Math.cos(c - step * 0.30) * rRoot, 32 + Math.sin(c - step * 0.30) * rRoot],
        [32 + Math.cos(c - step * 0.18) * rOuter, 32 + Math.sin(c - step * 0.18) * rOuter],
        [32 + Math.cos(c + step * 0.18) * rOuter, 32 + Math.sin(c + step * 0.18) * rOuter],
        [32 + Math.cos(c + step * 0.30) * rRoot, 32 + Math.sin(c + step * 0.30) * rRoot]
      ];
      pts.forEach(([x, y], k) => {
        d += (i === 0 && k === 0 ? 'M' : 'L') + `${x.toFixed(2)},${y.toFixed(2)} `;
      });
    }
    return d + 'Z';
  }
  const HD_GEAR_OUTER_PATH = buildPrecisionGearPath10();

  function getBasicGearVectorSVG(hd = true) {
    if (!hd) {
      return `<svg viewBox="0 0 28 28" fill="none" aria-hidden="true">
        <path fill-rule="evenodd" clip-rule="evenodd" d="M12.3 2.4C11.9 2.4 11.6 2.7 11.5 3.1L11.0 5.4C10.2 5.7 9.5 6.1 8.8 6.7L6.6 5.9C6.2 5.8 5.8 6.0 5.6 6.3L3.9 9.3C3.7 9.7 3.8 10.1 4.1 10.4L5.9 11.9C5.8 12.4 5.8 13.0 5.8 13.5L4.1 15.0C3.8 15.3 3.7 15.7 3.9 16.1L5.6 19.1C5.8 19.4 6.2 19.6 6.6 19.5L8.8 18.7C9.5 19.3 10.2 19.7 11.0 20.0L11.5 22.3C11.6 22.7 11.9 23.0 12.3 23.0H15.7C16.1 23.0 16.4 22.7 16.5 22.3L17.0 20.0C17.8 19.7 18.5 19.3 19.2 18.7L21.4 19.5C21.8 19.6 22.2 19.4 22.4 19.1L24.1 16.1C24.3 15.7 24.2 15.3 23.9 15.0L22.2 13.5C22.2 13.0 22.2 12.4 22.1 11.9L23.9 10.4C24.2 10.1 24.3 9.7 24.1 9.3L22.4 6.3C22.2 6.0 21.8 5.8 21.4 5.9L19.2 6.7C18.5 6.1 17.8 5.7 17.0 5.4L16.5 3.1C16.4 2.7 16.1 2.4 15.7 2.4H12.3ZM14 16.8C16.264 16.8 18.1 14.964 18.1 12.7C18.1 10.436 16.264 8.6 14 8.6C11.736 8.6 9.9 10.436 9.9 12.7C9.9 14.964 11.736 16.8 14 16.8Z" transform="translate(0, 1.3)" fill="currentColor" opacity="0.92"/>
      </svg>`;
    }
    // Approved HD-A: 10-Tooth Chamfered Hardware Gear with Crisp Inner Machined Bezel Ring!
    const bore = 'M32,19.2 A12.8,12.8 0 1,0 32,44.8 A12.8,12.8 0 1,0 32,19.2 Z';
    return `<svg viewBox="0 0 64 64" fill="none" aria-hidden="true">
      <path fill-rule="evenodd" clip-rule="evenodd" d="${HD_GEAR_OUTER_PATH} ${bore}" fill="currentColor"/>
      <circle cx="32" cy="32" r="9.2" stroke="currentColor" stroke-width="2.4" opacity="0.88"/>
      <circle cx="32" cy="32" r="3.2" fill="currentColor" opacity="0.80"/>
    </svg>`;
  }

  function getBasicInstStencilSVG(presetId, hd = true) {
    if (!hd) {
      // Compact Bold Stencil LOD (<38px: bold strokes & exaggerated pegs for subpixel clarity!)
      if (presetId === 'basic_gtr_3x3') {
        return `<svg viewBox="0 0 40 40" fill="none" aria-hidden="true"><g transform="rotate(45 20 20)">
          <path d="M17.8 2.8 C18.8 2.1, 21.2 2.1, 22.2 2.8 L21.8 8.4 H18.2 Z" fill="currentColor"/>
          <circle cx="16.2" cy="4.0" r="1.05" fill="currentColor"/><circle cx="16.2" cy="5.8" r="1.05" fill="currentColor"/><circle cx="16.2" cy="7.6" r="1.05" fill="currentColor"/>
          <circle cx="23.8" cy="4.0" r="1.05" fill="currentColor"/><circle cx="23.8" cy="5.8" r="1.05" fill="currentColor"/><circle cx="23.8" cy="7.6" r="1.05" fill="currentColor"/>
          <rect x="18.3" y="9.1" width="3.4" height="12.2" fill="currentColor"/>
          <path d="M20 19.2 C15.6 19.2, 13.6 21.4, 14.3 24.4 C14.7 26.0, 14.4 27.2, 13.3 28.8 C11.7 31.2, 12.6 36.2, 20.0 36.2 C27.4 36.2, 28.3 31.2, 26.7 28.8 C25.6 27.2, 25.3 26.0, 25.7 24.4 C26.4 21.4, 24.4 19.2, 20 19.2 Z" stroke="currentColor" stroke-width="2.3" fill="none"/>
          <circle cx="20" cy="25.0" r="2.6" stroke="currentColor" stroke-width="1.8"/>
          <path d="M22.8 24.2 C24.5 25.0, 25.1 27.8, 23.6 29.1 C22.3 29.8, 21.2 28.6, 21.9 26.8 Z" fill="currentColor"/>
          <path d="M16.8 31.5 H23.2 L22.7 33.0 H17.3 Z" fill="currentColor"/>
        </g></svg>`;
      }
      if (presetId === 'basic_gtr_6l') {
        return `<svg viewBox="0 0 40 40" fill="none" aria-hidden="true"><g transform="rotate(45 20 20)">
          <path d="M18.3 3.4 C19.5 1.9, 21.8 1.5, 22.8 2.2 C23.3 2.6, 22.9 4.2, 21.6 7.8 L21.2 9.2 L18.5 9.2 L18.3 5.2 Z" fill="currentColor"/>
          <line x1="17.0" y1="3.4" x2="17.2" y2="8.4" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"/>
          <rect x="18.4" y="9.8" width="3.0" height="11.6" fill="currentColor"/>
          <path fill-rule="evenodd" clip-rule="evenodd" d="M18.4 20.6 L14.4 22.8 C13.5 23.3, 13.4 24.3, 14.0 25.7 C14.6 27.1, 14.2 28.6, 12.6 31.8 L11.2 34.8 C10.6 36.1, 11.4 37.0, 13.0 36.8 L24.6 34.6 C26.2 34.3, 26.8 33.3, 26.3 31.8 L25.2 28.5 C24.8 27.3, 25.1 26.2, 26.4 24.0 L27.3 22.3 C27.8 21.3, 26.8 20.6, 25.8 21.4 L22.9 23.8 L21.4 20.6 Z M17.2 22.8 L21.8 22.8 L24.8 24.6 L23.5 28.4 L24.2 29.8 L17.2 29.8 Z M18.0 31.3 H22.4 V32.7 H18.0 Z" fill="currentColor"/>
          <rect x="18.1" y="24.5" width="3.7" height="1.7" rx="0.4" fill="currentColor"/>
          <rect x="18.1" y="27.1" width="3.7" height="1.7" rx="0.4" fill="currentColor"/>
        </g></svg>`;
      }
      if (presetId === 'basic_bass_4l') {
        return `<svg viewBox="0 0 40 40" fill="none" aria-hidden="true"><g transform="rotate(45 20 20)">
          <path d="M18.6 3.0 C18.8 1.6, 21.8 1.4, 22.6 2.8 C23.2 3.9, 22.2 5.2, 22.3 6.6 L22.6 8.4 L21.2 9.4 H18.7 Z" fill="currentColor"/>
          <circle cx="16.8" cy="3.2" r="1.1" fill="currentColor"/><circle cx="16.6" cy="5.4" r="1.1" fill="currentColor"/><circle cx="16.4" cy="7.6" r="1.1" fill="currentColor"/>
          <rect x="18.6" y="10.0" width="2.8" height="13.2" fill="currentColor"/>
          <path fill-rule="evenodd" clip-rule="evenodd" d="M16.0 19.6 C14.4 19.4, 13.8 21.6, 14.6 24.4 C15.1 26.2, 14.6 27.6, 13.5 29.3 C11.9 31.8, 12.9 36.2, 18.2 36.8 C23.4 37.3, 27.2 35.4, 26.6 31.4 C26.3 29.4, 25.3 28.0, 25.6 26.2 C26.0 24.0, 25.8 21.8, 24.5 21.8 C23.5 21.8, 23.0 23.6, 21.8 23.6 H18.2 C17.2 23.6, 17.0 19.8, 16.0 19.6 Z M17.3 24.2 H22.8 C23.6 26.6, 24.4 29.6, 25.2 32.2 C23.6 32.0, 21.8 30.8, 17.3 30.4 Z M18.3 32.6 H21.9 V34.4 H18.3 Z" fill="currentColor"/>
          <rect x="18.2" y="27.3" width="3.8" height="1.6" rx="0.4" fill="currentColor"/>
        </g></svg>`;
      }
      if (presetId === 'basic_uke_2x2') {
        return `<svg viewBox="0 0 40 40" fill="none" aria-hidden="true"><g transform="rotate(45 20 20)">
          <path d="M17.6 6.2 L20.0 5.3 L22.4 6.2 L21.9 11.4 H18.1 Z" fill="currentColor"/>
          <circle cx="16.0" cy="7.4" r="1.15" fill="currentColor"/><circle cx="16.2" cy="9.9" r="1.15" fill="currentColor"/>
          <circle cx="24.0" cy="7.4" r="1.15" fill="currentColor"/><circle cx="23.8" cy="9.9" r="1.15" fill="currentColor"/>
          <rect x="18.4" y="12.1" width="3.2" height="9.5" fill="currentColor"/>
          <path fill-rule="evenodd" clip-rule="evenodd" d="M20 20.8 C16.3 20.8, 14.6 22.8, 15.1 25.3 C15.4 26.6, 16.0 27.5, 15.2 28.9 C13.9 31.1, 14.6 35.8, 20.0 35.8 C25.4 35.8, 26.1 31.1, 24.8 28.9 C24.0 27.5, 24.6 26.6, 24.9 25.3 C25.4 22.8, 23.7 20.8, 20 20.8 Z M20 24.2 A2.4 2.4 0 1 0 20 29.0 A2.4 2.4 0 1 0 20 24.2 Z M17.4 31.6 H22.6 V33.0 H17.4 Z" fill="currentColor"/>
        </g></svg>`;
      }
      return `<svg viewBox="0 0 40 40" fill="none" aria-hidden="true"><g transform="rotate(45 20 20)">
        <path d="M15.2 6.5 V18.8 C15.2 21.8, 17.3 23.8, 20.0 23.8 C22.7 23.8, 24.8 21.8, 24.8 18.8 V6.5" stroke="currentColor" stroke-width="3.2" stroke-linecap="round"/>
        <line x1="20" y1="23.8" x2="20" y2="33.0" stroke="currentColor" stroke-width="3.2" stroke-linecap="round"/>
        <circle cx="20" cy="34.0" r="2.3" fill="currentColor"/>
      </g></svg>`;
    }

    // Approved HD-A High-Precision 64x64 Vectors (Realistic proportions, nut gap, stem+button pegs & double rosette!)
    if (presetId === 'basic_gtr_3x3') {
      const pegs = [6.4, 9.1, 11.8].map(y => `
        <line x1="27.0" y1="${y}" x2="29.4" y2="${y}" stroke="currentColor" stroke-width="0.95"/>
        <ellipse cx="26.5" cy="${y}" rx="1.05" ry="0.78" fill="currentColor"/>
        <line x1="34.6" y1="${y}" x2="37.0" y2="${y}" stroke="currentColor" stroke-width="0.95"/>
        <ellipse cx="37.5" cy="${y}" rx="1.05" ry="0.78" fill="currentColor"/>
      `).join('');
      return `<svg viewBox="0 0 64 64" fill="none" aria-hidden="true"><g transform="rotate(45 32 32)">
        <path d="M29.2 4.6 C30.4 4.1, 31.3 3.5, 32.0 3.5 C32.7 3.5, 33.6 4.1, 34.8 4.6 L34.3 13.5 H29.7 Z" fill="currentColor"/>
        ${pegs}
        <polygon points="29.8,14.4 34.2,14.4 34.8,33.5 29.2,33.5" fill="currentColor"/>
        <path fill-rule="evenodd" clip-rule="evenodd" d="M29.4 30.8 C24.0 30.6, 20.8 34.0, 21.6 38.6 C22.1 41.2, 21.7 42.9, 20.1 45.4 C17.8 49.0, 18.8 57.6, 26.8 59.3 C29.8 59.9, 34.2 59.9, 37.2 59.3 C45.2 57.6, 46.2 49.0, 43.9 45.4 C42.3 42.9, 41.8 41.2, 42.5 38.4 C43.1 35.8, 42.0 34.2, 40.3 34.8 C38.7 35.4, 37.4 36.2, 36.2 35.2 C35.2 34.4, 34.8 32.5, 34.6 30.8 Z M32 35.8 A4.8 4.8 0 1 0 32 45.4 A4.8 4.8 0 1 0 32 35.8 Z M36.5 38.2 C39.2 39.2, 40.6 43.2, 39.5 46.2 C38.8 48.0, 36.2 48.2, 35.4 46.5 C34.8 45.2, 36.2 43.2, 36.5 38.2 Z M26.6 50.6 H37.4 L37.1 52.3 C35.2 53.2, 28.8 53.2, 26.9 52.3 Z" fill="currentColor"/>
        <path fill-rule="evenodd" clip-rule="evenodd" d="M32 36.75 A3.85 3.85 0 1 0 32 44.45 A3.85 3.85 0 1 0 32 36.75 Z M32 37.55 A3.05 3.05 0 1 0 32 43.65 A3.05 3.05 0 1 0 32 37.55 Z" fill="currentColor"/>
      </g></svg>`;
    }
    if (presetId === 'basic_gtr_6l') {
      const pegs6 = [0, 1, 2, 3, 4, 5].map(i => {
        const px = 31.3 - i * 0.78, py = 5.0 + i * 1.48;
        return `<line x1="${(px - 1.5).toFixed(2)}" y1="${(py - 0.65).toFixed(2)}" x2="${(px + 0.3).toFixed(2)}" y2="${(py + 0.35).toFixed(2)}" stroke="currentColor" stroke-width="0.82"/><circle cx="${(px - 1.75).toFixed(2)}" cy="${(py - 0.80).toFixed(2)}" r="0.72" fill="currentColor"/>`;
      }).join('');
      return `<svg viewBox="0 0 64 64" fill="none" aria-hidden="true"><g transform="rotate(45 32 32)">
        <path d="M32.4 3.6 L34.6 3.8 L32.8 13.6 H30.1 L28.2 11.4 Z" fill="currentColor"/>
        ${pegs6}
        <polygon points="30.2,14.5 33.8,14.5 34.3,35.2 29.7,35.2" fill="currentColor"/>
        <path fill-rule="evenodd" clip-rule="evenodd" d="M29.7 33.4 C28.2 34.4, 26.8 34.0, 25.8 32.0 L24.6 29.2 C24.2 28.4, 23.6 28.8, 23.3 30.2 L22.2 34.2 C21.9 35.2, 22.8 36.6, 23.8 39.2 C24.6 41.4, 23.8 44.2, 21.4 48.6 C20.5 50.2, 20.6 51.4, 21.6 53.2 L24.8 58.6 C25.5 59.7, 26.4 59.7, 27.4 58.4 L30.8 54.4 C31.6 53.5, 32.6 53.5, 33.5 54.4 L36.8 58.0 C37.8 59.0, 38.6 58.9, 39.4 57.6 L42.2 52.8 C43.0 51.4, 43.0 50.2, 42.2 47.6 L40.2 41.2 C39.7 39.4, 40.0 37.8, 41.2 35.8 C41.8 34.6, 41.5 33.2, 40.4 31.4 C39.7 30.4, 39.1 30.8, 39.0 32.0 C38.8 34.2, 37.2 35.6, 34.3 34.8 Z M28.6 35.8 C30.4 37.2, 34.6 37.6, 37.8 35.8 C38.4 35.4, 39.2 36.2, 38.6 38.2 C37.8 40.8, 38.5 44.4, 40.8 49.4 C41.2 50.2, 40.4 50.9, 39.6 50.2 C37.4 48.2, 35.4 47.4, 27.6 47.2 C26.6 47.2, 26.2 46.2, 26.8 44.6 C27.8 42.0, 28.4 39.2, 27.8 36.6 C27.6 35.8, 28.1 35.4, 28.6 35.8 Z M29.2 48.8 H35.4 V50.6 H29.2 Z" fill="currentColor"/>
        <rect x="29.6" y="38.5" width="4.8" height="1.7" rx="0.6" fill="currentColor"/>
        <g transform="rotate(9 32 44.2)"><rect x="29.4" y="43.3" width="5.2" height="1.8" rx="0.6" fill="currentColor"/></g>
      </g></svg>`;
    }
    if (presetId === 'basic_bass_4l') {
      const bassPegs = [0, 1, 2, 3].map(i => {
        const px = 30.6 - i * 0.48, py = 4.6 + i * 2.25;
        return `<line x1="${(px - 2.1).toFixed(2)}" y1="${(py - 0.3).toFixed(2)}" x2="${(px + 0.5).toFixed(2)}" y2="${(py + 0.2).toFixed(2)}" stroke="currentColor" stroke-width="0.95"/><circle cx="${(px - 2.45).toFixed(2)}" cy="${(py - 0.38).toFixed(2)}" r="1.12" fill="currentColor"/>`;
      }).join('');
      return `<svg viewBox="0 0 64 64" fill="none" aria-hidden="true"><g transform="rotate(45 32 32)">
        <path d="M30.8 3.2 C31.6 1.8, 35.0 1.8, 36.0 3.6 C36.8 5.0, 35.4 6.8, 35.6 8.8 L36.3 12.0 L34.0 13.8 H30.2 Z" fill="currentColor"/>
        ${bassPegs}
        <polygon points="30.4,14.7 33.7,14.7 34.3,37.8 29.8,37.8" fill="currentColor"/>
        <path fill-rule="evenodd" clip-rule="evenodd" d="M25.6 29.8 C24.0 29.6, 23.0 32.4, 23.9 36.8 C24.6 40.0, 23.8 42.6, 22.0 45.6 C19.4 50.0, 20.8 58.2, 29.4 59.5 C36.8 60.5, 43.2 57.6, 42.4 51.4 C41.9 48.0, 40.4 45.6, 40.9 42.6 C41.5 39.2, 41.3 35.6, 39.6 35.6 C38.3 35.6, 37.7 38.4, 35.8 38.4 H28.2 C26.8 38.2, 26.8 30.0, 25.6 29.8 Z M27.8 39.2 H36.4 C37.8 39.4, 38.4 41.8, 38.0 44.6 C37.6 47.0, 40.2 49.6, 40.8 53.2 C41.2 55.6, 39.8 57.6, 38.0 57.8 C39.4 56.2, 39.4 53.4, 37.8 51.4 C36.4 49.8, 34.4 49.4, 27.6 49.2 C26.6 47.0, 27.0 43.2, 27.8 39.2 Z M29.2 53.2 H34.8 V56.2 H29.2 Z" fill="currentColor"/>
        <rect x="29.4" y="44.8" width="5.4" height="1.85" rx="0.6" fill="currentColor"/>
      </g></svg>`;
    }
    if (presetId === 'basic_uke_2x2') {
      const ukePegs = [12.4, 15.6].map(y => `
        <line x1="26.8" y1="${y}" x2="29.2" y2="${y}" stroke="currentColor" stroke-width="1.0"/><ellipse cx="26.2" cy="${y}" rx="1.1" ry="0.85" fill="currentColor"/>
        <line x1="34.8" y1="${y}" x2="37.2" y2="${y}" stroke="currentColor" stroke-width="1.0"/><ellipse cx="37.8" cy="${y}" rx="1.1" ry="0.85" fill="currentColor"/>
      `).join('');
      return `<svg viewBox="0 0 64 64" fill="none" aria-hidden="true"><g transform="rotate(45 32 32)">
        <path d="M28.8 10.4 C30.2 10.0, 31.2 9.1, 32.0 9.1 C32.8 9.1, 33.8 10.0, 35.2 10.4 L34.5 18.0 H29.5 Z" fill="currentColor"/>
        ${ukePegs}
        <polygon points="29.8,19.0 34.2,19.0 34.7,35.0 29.3,35.0" fill="currentColor"/>
        <path fill-rule="evenodd" clip-rule="evenodd" d="M32 33.6 C26.2 33.6, 23.4 36.8, 24.3 40.8 C24.8 42.9, 25.6 44.2, 24.3 46.5 C22.2 50.0, 23.4 57.8, 32.0 57.8 C40.6 57.8, 41.8 50.0, 39.7 46.5 C38.4 44.2, 39.2 42.9, 39.7 40.8 C40.6 36.8, 37.8 33.6, 32 33.6 Z M32 38.8 A3.8 3.8 0 1 0 32 46.4 A3.8 3.8 0 1 0 32 38.8 Z M27.8 50.8 H36.2 V52.8 H27.8 Z" fill="currentColor"/>
      </g></svg>`;
    }
    return `<svg viewBox="0 0 64 64" fill="none" aria-hidden="true"><g transform="rotate(45 32 32)">
      <path d="M25.0 9.5 V29.5 C25.0 34.2, 28.0 37.2, 32.0 37.2 C36.0 37.2, 39.0 34.2, 39.0 29.5 V9.5" stroke="currentColor" stroke-width="3.4" stroke-linecap="round"/>
      <rect x="29.4" y="38.2" width="5.2" height="2.4" rx="1.0" fill="currentColor"/>
      <line x1="32" y1="40.4" x2="32" y2="52.0" stroke="currentColor" stroke-width="3.0" stroke-linecap="round"/>
      <circle cx="32" cy="54.0" r="3.1" fill="currentColor"/>
      <path d="M19.5 13.5 C17.4 17.0, 17.4 21.8, 19.5 25.3" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" opacity="0.72"/>
      <path d="M44.5 13.5 C46.6 17.0, 46.6 21.8, 44.5 25.3" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" opacity="0.72"/>
    </g></svg>`;
  }
  function mkStrings(midis) {
    const len = midis.length;
    return midis.map((m, idx) => ({ num: len - idx, midi: m, centsOffset: 0 }));
  }

  function mkKalimbaSeq(midis) {
    return midis.map((m, idx) => ({ num: idx + 1, midi: m, centsOffset: 0 }));
  }

  function mkKalimbaSymFromAsc(midisAsc) {
    // Physical Kalimba tine order: even tines (#N..#2) left-to-center, #1 center longest tine, odd tines (#3..#N) center-to-right
    const leftEvens = [];
    const rightOdds = [];
    for (let i = 1; i < midisAsc.length; i++) {
      const num = i + 1;
      const item = { num, midi: midisAsc[i], centsOffset: 0 };
      if (num % 2 === 0) leftEvens.push(item);
      else rightOdds.push(item);
    }
    leftEvens.reverse();
    const center = { num: 1, midi: midisAsc[0], centsOffset: 0 };
    return [...leftEvens, center, ...rightOdds];
  }

  function mkKalimbaSymLayout() {
    return mkKalimbaSymFromAsc([60, 62, 64, 65, 67, 69, 71, 72, 74, 76, 77, 79, 81, 83, 84, 86, 88]);
  }

  function mkDiatonicHarp(minMidi, maxMidi, scalePcs, semitoneShift = 0) {
    const pcSet = new Set(scalePcs);
    const midis = [];
    for (let m = minMidi; m <= maxMidi; m++) {
      if (pcSet.has(((m % 12) + 12) % 12)) midis.push(m + semitoneShift);
    }
    return mkStrings(midis);
  }

  const PCS_C_MAJ = [0, 2, 4, 5, 7, 9, 11];
  const PCS_EB_MAJ = [0, 2, 3, 5, 7, 8, 10];
  const PCS_G_MAJ = [0, 2, 4, 6, 7, 9, 11];

  const PRO_INSTRUMENTS = [
    {
      id: 'pro_chromatic', cat: 'chromatic', nameKo: '크로매틱 (무제약)', nameEn: 'Chromatic (Full)',
      tunings: [{ id: 'pro_chr_all', nameKo: '12반음계 자동 감지', nameEn: '12-Note Auto', poly: false, strings: [] }]
    },
    {
      id: 'pro_free_custom', cat: 'chromatic', isFreeCustom: true,
      nameKo: '자유 커스텀 (일회용)', nameEn: 'Free Custom (Disposable)',
      tunings: [{ id: 'pro_free_1str', nameKo: '1~49현 즉석 구성 · 비저장', nameEn: '1–49 Str Scratchpad · Unsaved', poly: true, strings: [{ num: 1, midi: 57, centsOffset: 0, alias: '' }] }]
    },
    {
      id: 'gtr6', cat: 'guitar', nameKo: '6현 기타', nameEn: '6-String Guitar',
      tunings: [
        { id: 'gtr6_std', nameKo: 'Standard (E2–E4)', nameEn: 'Standard (E2–E4)', poly: true, strings: mkStrings([40, 45, 50, 55, 59, 64]) },
        { id: 'gtr6_dropd', nameKo: 'Drop D (D2–E4)', nameEn: 'Drop D (D2–E4)', poly: true, strings: mkStrings([38, 45, 50, 55, 59, 64]) },
        { id: 'gtr6_eb', nameKo: 'Half-Step Down (E♭2–E♭4)', nameEn: 'E♭ Standard', poly: true, notation: { acc: 'flat', white: 'off' }, strings: mkStrings([39, 44, 49, 54, 58, 63]) },
        { id: 'gtr6_dstd', nameKo: 'D Standard (D2–D4)', nameEn: 'D Standard', poly: true, strings: mkStrings([38, 43, 48, 53, 57, 62]) },
        { id: 'gtr6_dadgad', nameKo: 'DADGAD (D2–D4)', nameEn: 'DADGAD', poly: true, strings: mkStrings([38, 45, 50, 55, 57, 62]) },
        { id: 'gtr6_opend', nameKo: 'Open D (D2–D4)', nameEn: 'Open D', poly: true, strings: mkStrings([38, 45, 50, 54, 57, 62]) },
        { id: 'gtr6_openg', nameKo: 'Open G (D2–D4)', nameEn: 'Open G', poly: true, strings: mkStrings([38, 43, 50, 55, 59, 62]) }
      ]
    },
    {
      id: 'gtr7', cat: 'guitar', nameKo: '7현 기타', nameEn: '7-String Guitar',
      tunings: [
        { id: 'gtr7_std', nameKo: 'Standard (B1–E4)', nameEn: 'Standard (B1–E4)', poly: false, strings: mkStrings([35, 40, 45, 50, 55, 59, 64]) },
        { id: 'gtr7_dropa', nameKo: 'Drop A (A1–E4)', nameEn: 'Drop A (A1–E4)', poly: false, strings: mkStrings([33, 40, 45, 50, 55, 59, 64]) }
      ]
    },
    {
      id: 'gtr8', cat: 'guitar', nameKo: '8현 기타', nameEn: '8-String Guitar',
      tunings: [
        { id: 'gtr8_std', nameKo: 'Standard (F♯1–E4)', nameEn: 'Standard (F♯1–E4)', poly: false, notation: { acc: 'sharp', white: 'off' }, strings: mkStrings([30, 35, 40, 45, 50, 55, 59, 64]) },
        { id: 'gtr8_drope', nameKo: 'Drop E (E1–E4)', nameEn: 'Drop E (E1–E4)', poly: false, strings: mkStrings([28, 35, 40, 45, 50, 55, 59, 64]) }
      ]
    },
    {
      id: 'gtr9', cat: 'guitar', nameKo: '9현 기타', nameEn: '9-String Guitar',
      tunings: [
        { id: 'gtr9_std', nameKo: 'Standard (C♯1–E4)', nameEn: 'Standard (C♯1–E4)', poly: false, notation: { acc: 'sharp', white: 'off' }, strings: mkStrings([25, 30, 35, 40, 45, 50, 55, 59, 64]) }
      ]
    },
    {
      id: 'baritone', cat: 'guitar', nameKo: '바리톤 기타 · Bass VI', nameEn: 'Baritone & Bass VI',
      tunings: [
        { id: 'bari_b', nameKo: 'B Standard (B1–B3)', nameEn: 'B Standard (B1–B3)', poly: false, notation: { acc: 'sharp', white: 'off' }, strings: mkStrings([35, 40, 45, 50, 54, 59]) },
        { id: 'bari_a', nameKo: 'A Standard (A1–A3)', nameEn: 'A Standard (A1–A3)', poly: false, strings: mkStrings([33, 38, 43, 48, 52, 57]) },
        { id: 'bass_vi', nameKo: 'Bass VI (E1–E3)', nameEn: 'Bass VI (E1–E3)', poly: false, strings: mkStrings([28, 33, 38, 43, 47, 52]) }
      ]
    },
    {
      id: 'gtr12', cat: 'guitar', nameKo: '12현 기타', nameEn: '12-String Guitar',
      tunings: [
        { id: 'gtr12_std', nameKo: 'Standard 12현 (E3·E2–E4)', nameEn: 'Standard 12-Str', poly: false, strings: mkStrings([52, 40, 57, 45, 62, 50, 67, 55, 59, 59, 64, 64]) }
      ]
    },
    {
      id: 'bass4', cat: 'bass', nameKo: '4현 베이스', nameEn: '4-String Bass',
      tunings: [
        { id: 'bass4_std', nameKo: 'Standard (E1–G2)', nameEn: 'Standard (E1–G2)', poly: false, strings: mkStrings([28, 33, 38, 43]) },
        { id: 'bass4_dropd', nameKo: 'Drop D (D1–G2)', nameEn: 'Drop D (D1–G2)', poly: false, strings: mkStrings([26, 33, 38, 43]) }
      ]
    },
    {
      id: 'bass5', cat: 'bass', nameKo: '5현 베이스', nameEn: '5-String Bass',
      tunings: [
        { id: 'bass5_lowb', nameKo: 'Low B Standard (B0–G2)', nameEn: 'Low B (B0–G2)', poly: false, strings: mkStrings([23, 28, 33, 38, 43]) },
        { id: 'bass5_highc', nameKo: 'Tenor High C (E1–C3)', nameEn: 'High C (E1–C3)', poly: false, strings: mkStrings([28, 33, 38, 43, 48]) }
      ]
    },
    {
      id: 'bass6', cat: 'bass', nameKo: '6현 베이스', nameEn: '6-String Bass',
      tunings: [
        { id: 'bass6_std', nameKo: 'Standard (B0–C3)', nameEn: 'Standard (B0–C3)', poly: false, strings: mkStrings([23, 28, 33, 38, 43, 48]) }
      ]
    },
    {
      id: 'violin', cat: 'bowed', nameKo: '바이올린 (4·5·6현·옥타브)', nameEn: 'Violin Family',
      tunings: [
        { id: 'vln_4', nameKo: '4현 Standard (G3–E5)', nameEn: '4-Str Standard (G3–E5)', poly: false, strings: mkStrings([55, 62, 69, 76]) },
        { id: 'vln_5', nameKo: '5현 바이올린 (C3–E5)', nameEn: '5-Str Violin (C3–E5)', poly: false, strings: mkStrings([48, 55, 62, 69, 76]) },
        { id: 'vln_6', nameKo: '6현 일렉 바이올린 (F2–E5)', nameEn: '6-Str Electric (F2–E5)', poly: false, strings: mkStrings([41, 48, 55, 62, 69, 76]) },
        { id: 'vln_oct', nameKo: '옥타브 바이올린 (G2–E4)', nameEn: 'Octave Violin (G2–E4)', poly: false, strings: mkStrings([43, 50, 57, 64]) }
      ]
    },
    {
      id: 'viola', cat: 'bowed', nameKo: '비올라', nameEn: 'Viola',
      tunings: [{ id: 'vla_std', nameKo: 'Standard (C3–A4)', nameEn: 'Standard (C3–A4)', poly: false, strings: mkStrings([48, 55, 62, 69]) }]
    },
    {
      id: 'cello', cat: 'bowed', nameKo: '첼로 (4·5현)', nameEn: 'Cello (4 & 5-Str)',
      tunings: [
        { id: 'vc_4', nameKo: '4현 Standard (C2–A3)', nameEn: '4-Str Standard (C2–A3)', poly: false, strings: mkStrings([36, 43, 50, 57]) },
        { id: 'vc_5e', nameKo: '5현 High-E (C2–E4)', nameEn: '5-Str High-E (C2–E4)', poly: false, strings: mkStrings([36, 43, 50, 57, 64]) },
        { id: 'vc_5f', nameKo: '5현 Low-F (F1–A3)', nameEn: '5-Str Low-F (F1–A3)', poly: false, strings: mkStrings([29, 36, 43, 50, 57]) }
      ]
    },
    {
      id: 'contrabass', cat: 'bowed', nameKo: '콘트라베이스 (4·5현·Ext)', nameEn: 'Double Bass',
      tunings: [
        { id: 'db_4', nameKo: '4현 오케스트라 (E1–G2)', nameEn: 'Orchestral (E1–G2)', poly: false, strings: mkStrings([28, 33, 38, 43]) },
        { id: 'db_solo', nameKo: '솔로 튜닝 (F♯1–A2)', nameEn: 'Solo (F♯1–A2)', poly: false, notation: { acc: 'sharp', white: 'off' }, strings: mkStrings([30, 35, 40, 45]) },
        { id: 'db_5b', nameKo: '5현 Low-B (B0–G2)', nameEn: '5-Str Low-B (B0–G2)', poly: false, strings: mkStrings([23, 28, 33, 38, 43]) },
        { id: 'db_cext', nameKo: 'Low-C 익스텐션 (C1–G2)', nameEn: 'Low-C Ext (C1–G2)', poly: false, strings: mkStrings([24, 33, 38, 43]) }
      ]
    },
    {
      id: 'gamba', cat: 'bowed', nameKo: '비올라 다 감바 (6현)', nameEn: 'Viola da Gamba',
      tunings: [{ id: 'gamba_bass', nameKo: '6현 베이스 비올 (D2–D4)', nameEn: '6-Str Bass Viol (D2–D4)', poly: false, strings: mkStrings([38, 43, 48, 52, 57, 62]) }]
    },
    {
      id: 'ukulele', cat: 'plucked', nameKo: '우쿨렐레', nameEn: 'Ukulele',
      tunings: [
        { id: 'uke_hg', nameKo: 'High-G (G4–A4)', nameEn: 'High-G (G4–A4)', poly: true, strings: mkStrings([67, 60, 64, 69]) },
        { id: 'uke_lg', nameKo: 'Low-G (G3–A4)', nameEn: 'Low-G (G3–A4)', poly: true, strings: mkStrings([55, 60, 64, 69]) },
        { id: 'uke_bari', nameKo: 'Baritone (D3–E4)', nameEn: 'Baritone (D3–E4)', poly: true, strings: mkStrings([50, 55, 59, 64]) }
      ]
    },
    {
      id: 'mandolin', cat: 'plucked', nameKo: '만돌린', nameEn: 'Mandolin',
      tunings: [{ id: 'mando_std', nameKo: 'Standard (G3–E5)', nameEn: 'Standard (G3–E5)', poly: true, strings: mkStrings([55, 62, 69, 76]) }]
    },
    {
      id: 'banjo5', cat: 'plucked', nameKo: '밴조', nameEn: 'Banjo',
      tunings: [
        { id: 'banjo_og', nameKo: '5현 Open G (g4·D3·G3·B3·D4)', nameEn: '5-Str Open G (g4·D3·G3·B3·D4)', poly: true, strings: mkStrings([67, 50, 55, 59, 62]) },
        { id: 'banjo_dc', nameKo: '5현 Double C (g4·C3·G3·C4·D4)', nameEn: '5-Str Double C (g4·C3·G3·C4·D4)', poly: true, strings: mkStrings([67, 48, 55, 60, 62]) },
        { id: 'banjo_sawmill', nameKo: '5현 Sawmill (g4·D3·G3·C4·D4)', nameEn: '5-Str Sawmill (g4·D3·G3·C4·D4)', poly: true, strings: mkStrings([67, 50, 55, 60, 62]) },
        { id: 'banjo_tenor', nameKo: '4현 Tenor Standard (C3·G3·D4·A4)', nameEn: '4-Str Tenor Standard (C3–A4)', poly: true, strings: mkStrings([48, 55, 62, 69]) },
        { id: 'banjo_irish', nameKo: '4현 Irish Tenor (G2·D3·A3·E4)', nameEn: '4-Str Irish Tenor (G2–E4)', poly: true, strings: mkStrings([43, 50, 57, 64]) },
        { id: 'banjo_plectrum', nameKo: '4현 Plectrum (C3·G3·B3·D4)', nameEn: '4-Str Plectrum (C3–D4)', poly: true, strings: mkStrings([48, 55, 59, 62]) },
        { id: 'banjo_chicago', nameKo: '4현 Chicago (D3·G3·B3·E4)', nameEn: '4-Str Chicago (D3–E4)', poly: true, strings: mkStrings([50, 55, 59, 64]) },
        { id: 'banjo_gtr6', nameKo: '6현 Guitar Banjo (E2–E4)', nameEn: '6-Str Guitar Banjo (E2–E4)', poly: true, strings: mkStrings([40, 45, 50, 55, 59, 64]) }
      ]
    },
    {
      id: 'harp47', cat: 'plucked', cfMarkers: true, nameKo: '47현 콘서트 페달 하프', nameEn: '47-String Concert Harp',
      tunings: [
        {
          id: 'harp47_cmaj',
          nameKo: 'C장조 표준 (C1–G7 · 47현)',
          nameEn: 'C Major Standard (C1–G7 · 47-Str)',
          poly: false,
          strings: mkDiatonicHarp(24, 103, PCS_C_MAJ)
        },
        {
          id: 'harp47_cbmaj',
          nameKo: 'C♭장조 플랫 원조 (C♭1–G♭7 · 47현)',
          nameEn: 'C♭ Major Flat Open (C♭1–G♭7 · 47-Str)',
          poly: false,
          notation: { acc: 'flat', white: 'flat_cb_fb' },
          strings: mkDiatonicHarp(24, 103, PCS_C_MAJ, -1)
        },
        {
          id: 'harp47_ebmaj',
          nameKo: 'E♭장조 세팅 (C1–G7 · 47현)',
          nameEn: 'E♭ Major Setting (C1–G7 · 47-Str)',
          poly: false,
          notation: { acc: 'flat', white: 'off' },
          strings: mkDiatonicHarp(24, 103, PCS_EB_MAJ)
        }
      ]
    },
    {
      id: 'harp_lever', cat: 'plucked', cfMarkers: true, nameKo: '34·38현 레버 하프', nameEn: '34 & 38-String Lever Harp',
      tunings: [
        {
          id: 'harp34_eb',
          nameKo: '34현 E♭장조 표준 (C2–A6)',
          nameEn: '34-Str E♭ Major Standard (C2–A6)',
          poly: false,
          notation: { acc: 'flat', white: 'off' },
          strings: mkDiatonicHarp(36, 93, PCS_EB_MAJ)
        },
        {
          id: 'harp34_c',
          nameKo: '34현 C장조 (C2–A6)',
          nameEn: '34-Str C Major (C2–A6)',
          poly: false,
          strings: mkDiatonicHarp(36, 93, PCS_C_MAJ)
        },
        {
          id: 'harp38_eb',
          nameKo: '38현 E♭장조 (A♭1–C7)',
          nameEn: '38-Str E♭ Major (A♭1–C7)',
          poly: false,
          notation: { acc: 'flat', white: 'off' },
          strings: mkDiatonicHarp(32, 96, PCS_EB_MAJ)
        },
        {
          id: 'harp38_c',
          nameKo: '38현 C장조 (A1–C7)',
          nameEn: '38-Str C Major (A1–C7)',
          poly: false,
          strings: mkDiatonicHarp(33, 96, PCS_C_MAJ)
        }
      ]
    },
    {
      id: 'harp_lap', cat: 'plucked', cfMarkers: true, nameKo: '22·26현 소형(랩) 하프', nameEn: '22 & 26-String Lap Harp',
      tunings: [
        {
          id: 'harp26_c',
          nameKo: '26현 C장조 표준 (C3–G6)',
          nameEn: '26-Str C Major (C3–G6)',
          poly: false,
          strings: mkDiatonicHarp(48, 91, PCS_C_MAJ)
        },
        {
          id: 'harp26_eb',
          nameKo: '26현 E♭장조 (C3–G6)',
          nameEn: '26-Str E♭ Major (C3–G6)',
          poly: false,
          notation: { acc: 'flat', white: 'off' },
          strings: mkDiatonicHarp(48, 91, PCS_EB_MAJ)
        },
        {
          id: 'harp22_c',
          nameKo: '22현 C장조 (C3–C6)',
          nameEn: '22-Str C Major (C3–C6)',
          poly: false,
          strings: mkDiatonicHarp(48, 84, PCS_C_MAJ)
        },
        {
          id: 'harp22_g',
          nameKo: '22현 G장조 (G2–G5)',
          nameEn: '22-Str G Major (G2–G5)',
          poly: false,
          notation: { acc: 'sharp', white: 'off' },
          strings: mkDiatonicHarp(43, 79, PCS_G_MAJ)
        }
      ]
    },
    {
      id: 'lyre_harp', cat: 'plucked', cfMarkers: true, nameKo: '16·19현 리라 하프', nameEn: '16 & 19-String Lyre Harp',
      tunings: [
        {
          id: 'lyre16_c',
          nameKo: '16현 C장조 표준 (G3–A5)',
          nameEn: '16-Str C Major (G3–A5)',
          poly: false,
          strings: mkDiatonicHarp(55, 81, PCS_C_MAJ)
        },
        {
          id: 'lyre19_c',
          nameKo: '19현 C장조 표준 (F3–C6)',
          nameEn: '19-Str C Major (F3–C6)',
          poly: false,
          strings: mkDiatonicHarp(53, 84, PCS_C_MAJ)
        }
      ]
    },
    {
      id: 'kalimba17', cat: 'idiophone', nameKo: '17음 칼림바', nameEn: '17-Key Kalimba',
      tunings: [
        {
          id: 'kal17_c_sym',
          layout: 'kalimba_sym',
          nameKo: 'C장조 · 실물 좌우 대칭 (C4–E6)',
          nameEn: 'C Major · Physical Layout (C4–E6)',
          poly: false,
          strings: mkKalimbaSymFromAsc([60,62,64,65,67,69,71,72,74,76,77,79,81,83,84,86,88])
        },
        {
          id: 'kal17_c_seq',
          nameKo: 'C장조 · 음계순 (C4–E6)',
          nameEn: 'C Major · Scale Order (C4–E6)',
          poly: false,
          strings: mkKalimbaSeq([60,62,64,65,67,69,71,72,74,76,77,79,81,83,84,86,88])
        },
        {
          id: 'kal17_b_sym',
          layout: 'kalimba_sym',
          nameKo: 'B장조 · 실물 좌우 대칭 (B3–D♯6)',
          nameEn: 'B Major · Physical Layout (B3–D♯6)',
          poly: false,
          notation: { acc: 'sharp', white: 'off' },
          strings: mkKalimbaSymFromAsc([59,61,63,64,66,68,70,71,73,75,76,78,80,82,83,85,87])
        },
        {
          id: 'kal17_g_sym',
          layout: 'kalimba_sym',
          nameKo: 'G장조 · 실물 좌우 대칭 (G3–B5)',
          nameEn: 'G Major · Physical Layout (G3–B5)',
          poly: false,
          notation: { acc: 'sharp', white: 'off' },
          strings: mkKalimbaSymFromAsc([55,57,59,60,62,64,66,67,69,71,72,74,76,78,79,81,83])
        }
      ]
    },
    {
      id: 'kalimba21', cat: 'idiophone', nameKo: '21음 칼림바', nameEn: '21-Key Kalimba',
      tunings: [
        {
          id: 'kal21_f_sym',
          layout: 'kalimba_sym',
          nameKo: 'F3 확장 · 실물 좌우 대칭 (F3–E6)',
          nameEn: 'F3–E6 · Physical Layout (21-Key)',
          poly: false,
          strings: mkKalimbaSymFromAsc([53,55,57,59,60,62,64,65,67,69,71,72,74,76,77,79,81,83,84,86,88])
        },
        {
          id: 'kal21_f_seq',
          nameKo: 'F3 확장 · 음계순 (F3–E6)',
          nameEn: 'F3–E6 · Scale Order (21-Key)',
          poly: false,
          strings: mkKalimbaSeq([53,55,57,59,60,62,64,65,67,69,71,72,74,76,77,79,81,83,84,86,88])
        }
      ]
    },
    {
      id: 'kalimba_mini', cat: 'idiophone', nameKo: '8·10음 미니 칼림바', nameEn: '8 & 10-Key Kalimba',
      tunings: [
        {
          id: 'kal10_c_sym',
          layout: 'kalimba_sym',
          nameKo: '10음 C장조 · 실물 대칭 (C4–E5)',
          nameEn: '10-Key C Maj · Physical (C4–E5)',
          poly: false,
          strings: mkKalimbaSymFromAsc([60,62,64,65,67,69,71,72,74,76])
        },
        {
          id: 'kal10_c_seq',
          nameKo: '10음 C장조 · 음계순 (C4–E5)',
          nameEn: '10-Key C Maj · Scale (C4–E5)',
          poly: false,
          strings: mkKalimbaSeq([60,62,64,65,67,69,71,72,74,76])
        },
        {
          id: 'kal8_c_sym',
          layout: 'kalimba_sym',
          nameKo: '8음 C장조 · 실물 대칭 (C4–C5)',
          nameEn: '8-Key C Maj · Physical (C4–C5)',
          poly: false,
          strings: mkKalimbaSymFromAsc([60,62,64,65,67,69,71,72])
        },
        {
          id: 'kal8_c_seq',
          nameKo: '8음 C장조 · 음계순 (C4–C5)',
          nameEn: '8-Key C Maj · Scale (C4–C5)',
          poly: false,
          strings: mkKalimbaSeq([60,62,64,65,67,69,71,72])
        }
      ]
    },
    {
      id: 'tongue_drum', cat: 'idiophone', nameKo: '스틸 텅드럼 (8·11·15음)', nameEn: 'Steel Tongue Drum',
      tunings: [
        {
          id: 'tdrum_8c',
          nameKo: '8음 C장조 1옥타브 (C4–C5)',
          nameEn: '8-Note C Major (C4–C5)',
          poly: false,
          strings: mkKalimbaSeq([60,62,64,65,67,69,71,72])
        },
        {
          id: 'tdrum_11c',
          nameKo: '11음 C장조 표준 (G3–C5)',
          nameEn: '11-Note C Major (G3–C5)',
          poly: false,
          strings: mkKalimbaSeq([55,57,59,60,62,64,65,67,69,71,72])
        },
        {
          id: 'tdrum_11d',
          nameKo: '11음 D장조 표준 (A3–D5)',
          nameEn: '11-Note D Major (A3–D5)',
          poly: false,
          notation: { acc: 'sharp', white: 'off' },
          strings: mkKalimbaSeq([57,59,61,62,64,66,67,69,71,73,74])
        },
        {
          id: 'tdrum_15c',
          nameKo: '15음 C장조 2옥타브 (C4–C6)',
          nameEn: '15-Note C Major 2-Oct (C4–C6)',
          poly: false,
          strings: mkKalimbaSeq([60,62,64,65,67,69,71,72,74,76,77,79,81,83,84])
        }
      ]
    },
    {
      id: 'handpan', cat: 'idiophone', nameKo: '핸드팬 (D Kurd · Amara)', nameEn: 'Handpan (9 & 10-Note)',
      tunings: [
        {
          id: 'hpan_dkurd9',
          nameKo: 'D Kurd 9음 (D3 · A3–A4)',
          nameEn: 'D Kurd 9 (D3 · A3–A4)',
          poly: false,
          notation: { acc: 'flat', white: 'off' },
          strings: mkKalimbaSeq([50, 57, 58, 60, 62, 64, 65, 67, 69])
        },
        {
          id: 'hpan_dkurd10',
          nameKo: 'D Kurd 10음 (D3 · A3–C5)',
          nameEn: 'D Kurd 10 (D3 · A3–C5)',
          poly: false,
          notation: { acc: 'flat', white: 'off' },
          strings: mkKalimbaSeq([50, 57, 58, 60, 62, 64, 65, 67, 69, 72])
        },
        {
          id: 'hpan_amara9',
          nameKo: 'D Amara / Celtic 9음 (D3 · A3–C5)',
          nameEn: 'D Amara / Celtic 9 (D3 · A3–C5)',
          poly: false,
          strings: mkKalimbaSeq([50, 57, 60, 62, 64, 65, 67, 69, 72])
        }
      ]
    }
  ];

  // ======================================================================
  // 3. Note Naming & Enharmonic System
  // ======================================================================
  const STD_EN_NOTES = ['C', 'C♯', 'D', 'E♭', 'E', 'F', 'F♯', 'G', 'A♭', 'A', 'B♭', 'B'];
  const NOTE_SYSTEMS = {
    english: {
      nat: { 0: 'C', 2: 'D', 4: 'E', 5: 'F', 7: 'G', 9: 'A', 11: 'B' },
      auto: { 1: 'C♯', 3: 'E♭', 6: 'F♯', 8: 'A♭', 10: 'B♭' },
      sharp: { 1: 'C♯', 3: 'D♯', 6: 'F♯', 8: 'G♯', 10: 'A♯' },
      flat: { 1: 'D♭', 3: 'E♭', 6: 'G♭', 8: 'A♭', 10: 'B♭' },
      wFlat: { 4: { n: 'F♭', s: 0 }, 11: { n: 'C♭', s: 1 } },
      wSharp: { 5: { n: 'E♯', s: 0 }, 0: { n: 'B♯', s: -1 } }
    },
    solfege: {
      nat: { 0: 'Do', 2: 'Re', 4: 'Mi', 5: 'Fa', 7: 'Sol', 9: 'La', 11: 'Si' },
      auto: { 1: 'Do♯', 3: 'Mi♭', 6: 'Fa♯', 8: 'La♭', 10: 'Si♭' },
      sharp: { 1: 'Do♯', 3: 'Re♯', 6: 'Fa♯', 8: 'Sol♯', 10: 'La♯' },
      flat: { 1: 'Re♭', 3: 'Mi♭', 6: 'Sol♭', 8: 'La♭', 10: 'Si♭' },
      wFlat: { 4: { n: 'Fa♭', s: 0 }, 11: { n: 'Do♭', s: 1 } },
      wSharp: { 5: { n: 'Mi♯', s: 0 }, 0: { n: 'Si♯', s: -1 } }
    },
    german: {
      nat: { 0: 'C', 2: 'D', 4: 'E', 5: 'F', 7: 'G', 9: 'A', 11: 'H' },
      auto: { 1: 'Cis', 3: 'Es', 6: 'Fis', 8: 'As', 10: 'B' },
      sharp: { 1: 'Cis', 3: 'Dis', 6: 'Fis', 8: 'Gis', 10: 'Ais' },
      flat: { 1: 'Des', 3: 'Es', 6: 'Ges', 8: 'As', 10: 'B' },
      wFlat: { 4: { n: 'Fes', s: 0 }, 11: { n: 'Ces', s: 1 } },
      wSharp: { 5: { n: 'Eis', s: 0 }, 0: { n: 'His', s: -1 } }
    }
  };

  // Concert semitone offset relative to written pitch: concertMidi = writtenMidi + TRANSPOSE_SEMI[key]
  const TRANSPOSE_SEMI = { C: 0, Bb: -2, Eb: 3, F: 5 };

  function decodeNotationCode(code) {
    if (code === 'sharp') return { acc: 'sharp', white: 'off' };
    if (code === 'flat') return { acc: 'flat', white: 'off' };
    if (code === 'sharp_es_bs') return { acc: 'sharp', white: 'sharp_es_bs' };
    if (code === 'flat_cb_fb') return { acc: 'flat', white: 'flat_cb_fb' };
    return { acc: 'auto', white: 'off' };
  }

  function encodeNotationCode(notObj) {
    if (!notObj) return 'auto';
    if (notObj.acc === 'sharp' && notObj.white === 'sharp_es_bs') return 'sharp_es_bs';
    if (notObj.acc === 'flat' && notObj.white === 'flat_cb_fb') return 'flat_cb_fb';
    if (notObj.acc === 'sharp') return 'sharp';
    if (notObj.acc === 'flat') return 'flat';
    return 'auto';
  }

  function getDefaultCustomSeeds() {
    return [
      {
        id: 'gayageum25_std',
        name: '25-String Gayageum · C Maj',
        nameEn: '25-String Gayageum · C Maj',
        nameKo: '25현 개량 가야금 · C장조',
        cfMarkers: true,
        notation: { acc: 'auto', white: 'off' },
        strings: mkStrings([31,33,35,36,38,40,41,43,45,47,48,50,52,53,55,57,59,60,62,64,65,67,69,71,72]).map(s => Object.assign({ alias: '' }, s))
      },
      {
        id: 'custom_harp_cb',
        name: 'Concert Harp C♭ Maj (7-Str)',
        nameEn: 'Concert Harp C♭ Maj (7-Str)',
        nameKo: '콘서트 하프 C♭ 장조 (7현)',
        cfMarkers: true,
        notation: { acc: 'flat', white: 'flat_cb_fb' },
        strings: [
          { num: 7, midi: 47, centsOffset: 0, alias: '' },
          { num: 6, midi: 49, centsOffset: 0, alias: '' },
          { num: 5, midi: 51, centsOffset: 0, alias: '' },
          { num: 4, midi: 52, centsOffset: 0, alias: '' },
          { num: 3, midi: 54, centsOffset: 0, alias: '' },
          { num: 2, midi: 56, centsOffset: 0, alias: '' },
          { num: 1, midi: 58, centsOffset: 0, alias: '' }
        ]
      }
    ];
  }


  const DIATONIC_MAJOR_PCS = [0, 2, 4, 5, 7, 9, 11];
  const CANONICAL_EXT_QUEUES = {
    gtr6_std:   { low: [35, 30, 25], high: [69, 74] },
    gtr6_dropd: { low: [33, 28],     high: [69] },
    gtr7_std:   { low: [30, 25],     high: [69] },
    bass4_std:  { low: [23, 18],     high: [48, 53] },
    bass5_lowb: { low: [18],         high: [48] },
    vln_4:      { low: [48, 41],     high: [83] },
    vc_4:       { low: [29],         high: [64] },
    db_4:       { low: [23],         high: [48] }
  };

  window.TUNER110_PRESETS = {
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
    mkStrings,
    mkKalimbaSeq,
    mkKalimbaSymFromAsc,
    mkKalimbaSymLayout,
    mkDiatonicHarp
  };
})();
