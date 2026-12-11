/**
 * HUD — DOM heads-up display rendered inside the #hud overlay.
 *
 * Two health bars: player (blue, top-left) and AI enemy (red, top-right).
 * `update(playerHealth, aiHealth)` sets the bar widths (0..100),
 * `showGameOver(winnerText)` displays a centered overlay announcing the winner.
 */
export class HUD {
  constructor() {
    const hud = document.getElementById('hud');
    if (!hud) throw new Error('HUD: #hud element not found');

    // ---- Player health bar (blue, top-left) ----
    this.playerBlock = this._makeBlock('Player', 'left', 'rgba(64, 156, 255, 0.95)');
    hud.appendChild(this.playerBlock.root);
    this.playerBar = this.playerBlock.bar;

    // ---- AI health bar (red, top-right) ----
    this.aiBlock = this._makeBlock('AI Enemy', 'right', 'rgba(255, 64, 64, 0.95)');
    hud.appendChild(this.aiBlock.root);
    this.aiBar = this.aiBlock.bar;

    this.playerHealth = 100;
    this.aiHealth = 100;
    this.gameOver = false;
  }

  /**
   * Builds one labeled health bar block.
   * @param {string} label
   * @param {'left'|'right'} [align]
   * @param {string} [barColor] — initial bar fill color.
   */
  _makeBlock(label, align = 'left', barColor = 'rgba(64, 156, 255, 0.95)') {
    const root = document.createElement('div');
    Object.assign(root.style, {
      position: 'absolute',
      top: '16px',
      [align]: '16px',
      width: '220px',
      pointerEvents: 'none',
    });

    const text = document.createElement('div');
    text.textContent = label;
    Object.assign(text.style, {
      fontSize: '12px',
      fontWeight: 'bold',
      letterSpacing: '1px',
      marginBottom: '4px',
      textShadow: '0 1px 2px rgba(0, 0, 0, 0.8)',
      color: 'rgba(230, 237, 243, 0.9)',
      textAlign: align,
    });
    root.appendChild(text);

    const track = document.createElement('div');
    Object.assign(track.style, {
      width: '100%',
      height: '10px',
      backgroundColor: 'rgba(0, 0, 0, 0.55)',
      border: '1px solid rgba(230, 237, 243, 0.25)',
      borderRadius: '3px',
      overflow: 'hidden',
    });
    root.appendChild(track);

    const bar = document.createElement('div');
    Object.assign(bar.style, {
      width: '100%',
      height: '100%',
      backgroundColor: barColor,
      transition: 'width 120ms ease-out',
    });
    track.appendChild(bar);

    return { root, bar };
  }

  /**
   * @param {number} playerHealth — player health in 0..100.
   * @param {number} aiHealth — AI robot health in 0..100.
   */
  update(playerHealth, aiHealth) {
    const clamp = (v) => Math.max(0, Math.min(100, v));
    this.playerHealth = clamp(playerHealth);
    this.aiHealth = clamp(aiHealth);

    this.playerBar.style.width = `${this.playerHealth}%`;
    this.playerBar.style.backgroundColor =
      this.playerHealth > 30 ? 'rgba(64, 156, 255, 0.95)' : 'rgba(255, 170, 40, 0.95)';
    this.aiBar.style.width = `${this.aiHealth}%`;
  }

  /**
   * Show/hide the "CLICK TO PLAY" hint. Mouse look (and firing) only work
   * while the canvas owns the pointer, so the player must never be left
   * unlocked without an explanation (game start, Esc, focus loss).
   * @param {boolean} locked true while the pointer is locked on the canvas
   */
  setPointerLocked(locked) {
    if (!this.clickHint) {
      this.clickHint = document.createElement('div');
      this.clickHint.textContent = 'CLICK TO PLAY';
      Object.assign(this.clickHint.style, {
        position: 'absolute',
        left: '50%',
        top: '60%',
        transform: 'translate(-50%, -50%)',
        padding: '10px 22px',
        backgroundColor: 'rgba(11, 14, 20, 0.7)',
        border: '1px solid rgba(140, 235, 255, 0.4)',
        borderRadius: '6px',
        color: 'rgba(230, 237, 243, 0.9)',
        fontSize: '15px',
        fontWeight: 'bold',
        letterSpacing: '2px',
        pointerEvents: 'none',
      });
      document.getElementById('hud').appendChild(this.clickHint);
    }
    this.clickHint.style.display = locked ? 'none' : 'block';
  }

  /**
   * Displays a centered overlay announcing the winner.
   * @param {string} winnerText — e.g. "YOU WIN" or "AI WINS".
   */
  showGameOver(winnerText) {
    if (this.gameOver) return;
    this.gameOver = true;

    this.gameOverOverlay = document.createElement('div');
    Object.assign(this.gameOverOverlay.style, {
      position: 'absolute',
      left: '50%',
      top: '50%',
      transform: 'translate(-50%, -50%)',
      padding: '24px 48px',
      backgroundColor: 'rgba(11, 14, 20, 0.85)',
      border: '2px solid rgba(230, 237, 243, 0.35)',
      borderRadius: '8px',
      color: '#e6edf3',
      fontSize: '36px',
      fontWeight: 'bold',
      letterSpacing: '2px',
      textAlign: 'center',
      textShadow: '0 2px 6px rgba(0, 0, 0, 0.8)',
      pointerEvents: 'none',
    });
    this.gameOverOverlay.textContent = winnerText;
    document.getElementById('hud').appendChild(this.gameOverOverlay);
  }
}

export default HUD;
