/**
 * MainMenu — DOM title-screen overlay rendered inside #app.
 *
 * Shows the game title and three buttons:
 *   - New Game:  invokes the `onStart` callback passed to the constructor,
 *                then removes itself (the caller builds the game loop here).
 *   - Load Game: placeholder — logs "coming soon".
 *   - Options:   placeholder — logs "coming soon".
 *
 * The overlay is absolutely positioned above the (not yet created) canvas,
 * so it can be appended before startGame() builds the renderer. When a real
 * game session starts, only New Game calls `onStart`; the menu removes its
 * DOM node and re-opens nothing (a fresh page load shows it again).
 */
export class MainMenu {
  /**
   * @param {() => void} onStart — invoked when New Game is clicked.
   * @throws if the #app mount point is missing.
   */
  constructor(onStart) {
    if (typeof onStart !== 'function') {
      throw new Error('MainMenu: onStart callback is required');
    }
    this.onStart = onStart;
    this.removed = false;

    const app = document.getElementById('app');
    if (!app) throw new Error('MainMenu: #app element not found');

    // ---- Root overlay ------------------------------------------------------
    this.root = document.createElement('div');
    this.root.className = 'main-menu';
    Object.assign(this.root.style, {
      position: 'absolute',
      inset: '0',
      zIndex: '30', // above #hud (z-index 10) and any later-added canvas
      display: 'flex',
      flexDirection: 'column',
      alignItems: 'center',
      justifyContent: 'center',
      gap: '18px',
      backgroundColor: 'rgba(11, 14, 20, 0.96)',
    });
    app.appendChild(this.root);

    // ---- Title -------------------------------------------------------------
    const title = document.createElement('div');
    title.textContent = 'FPS ROBOT DUEL';
    Object.assign(title.style, {
      fontSize: '44px',
      fontWeight: 'bold',
      letterSpacing: '6px',
      color: 'rgba(140, 235, 255, 0.95)',
      textShadow: '0 0 18px rgba(64, 156, 255, 0.55), 0 2px 4px rgba(0, 0, 0, 0.8)',
      marginBottom: '10px',
    });
    this.root.appendChild(title);

    const subtitle = document.createElement('div');
    subtitle.textContent = 'Select an option';
    Object.assign(subtitle.style, {
      fontSize: '13px',
      letterSpacing: '2px',
      color: 'rgba(230, 237, 243, 0.6)',
      marginBottom: '14px',
    });
    this.root.appendChild(subtitle);

    // ---- Buttons -------------------------------------------------------------
    this.root.appendChild(this._makeButton('New Game', () => this._start()));
    this.root.appendChild(
      this._makeButton('Load Game', () => console.log('Load Game — coming soon'))
    );
    this.root.appendChild(
      this._makeButton('Options', () => console.log('Options — coming soon'))
    );
  }

  /**
   * Builds one styled menu button. The menu must intercept mouse events (the
   * underlying #app has no pointer-events restriction, but the canvas is not
   * created yet — these styles keep the buttons clickable and self-contained).
   * @param {string} label
   * @param {() => void} onClick
   * @returns {HTMLButtonElement}
   */
  _makeButton(label, onClick) {
    const button = document.createElement('button');
    button.textContent = label;
    button.type = 'button';
    Object.assign(button.style, {
      width: '240px',
      padding: '12px 0',
      fontSize: '16px',
      fontWeight: 'bold',
      letterSpacing: '3px',
      textTransform: 'uppercase',
      color: 'rgba(230, 237, 243, 0.9)',
      backgroundColor: 'rgba(20, 27, 40, 0.9)',
      border: '1px solid rgba(140, 235, 255, 0.45)',
      borderRadius: '4px',
      cursor: 'pointer',
      fontFamily: 'inherit',
      transition: 'background-color 120ms ease-out, border-color 120ms ease-out',
    });
    button.addEventListener('mouseenter', () => {
      button.style.backgroundColor = 'rgba(64, 156, 255, 0.22)';
      button.style.borderColor = 'rgba(140, 235, 255, 0.9)';
    });
    button.addEventListener('mouseleave', () => {
      button.style.backgroundColor = 'rgba(20, 27, 40, 0.9)';
      button.style.borderColor = 'rgba(140, 235, 255, 0.45)';
    });
    button.addEventListener('click', onClick);
    return button;
  }

  /**
   * New Game handler: fires the registered callback once, then removes the
   * overlay so the caller's game loop takes over the screen.
   */
  _start() {
    if (this.removed) return;
    this.remove();
    this.onStart();
  }

  /** Removes the menu overlay from the DOM. Safe to call repeatedly. */
  remove() {
    if (this.removed) return;
    this.removed = true;
    if (this.root.parentNode) this.root.parentNode.removeChild(this.root);
  }

  /** Alias for remove() — matches the dispose-style cleanup of other UI classes. */
  dispose() {
    this.remove();
  }
}
