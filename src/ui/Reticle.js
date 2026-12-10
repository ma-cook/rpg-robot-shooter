/**
 * Reticle — DOM crosshair rendered inside the #hud overlay.
 *
 * A center dot plus four directional ticks. `update({ hitEnemy })` tints the
 * whole crosshair red while the current aim raycast is hitting the AI robot,
 * and `setFirstPerson(bool)` hides it entirely in third-person view.
 */
export class Reticle {
  constructor() {
    this.hitEnemy = false;

    // Color scheme (default cyan, red on enemy hit)
    this.defaultColor = 'rgba(140, 235, 255, 0.9)';
    this.hitColor = 'rgba(255, 64, 64, 0.95)';

    this.root = document.createElement('div');
    this.root.className = 'reticle';
    Object.assign(this.root.style, {
      position: 'absolute',
      left: '50%',
      top: '50%',
      width: '0px',
      height: '0px',
      pointerEvents: 'none',
    });

    this.dot = this._makePart(2, 2, 0, 0);
    // Center the 2x2 dot exactly on the screen center
    this.dot.style.transform = 'translate(-50%, -50%)';
    this.dot.style.borderRadius = '50%';

    // Four ticks: [width, height, centerXOffset, centerYOffset]
    this.ticks = [
      this._makePart(2, 10, 0, -16), // up
      this._makePart(2, 10, 0, 6),   // down
      this._makePart(10, 2, -16, 0), // left
      this._makePart(10, 2, 6, 0),   // right
    ];

    const hud = document.getElementById('hud');
    if (hud) hud.appendChild(this.root);
  }

  _makePart(width, height, offsetX, offsetY) {
    const el = document.createElement('div');
    Object.assign(el.style, {
      position: 'absolute',
      width: `${width}px`,
      height: `${height}px`,
      left: `${offsetX}px`,
      top: `${offsetY}px`,
      backgroundColor: this.defaultColor,
      boxShadow: '0 0 2px rgba(0, 0, 0, 0.8)',
    });
    this.root.appendChild(el);
    return el;
  }

  /**
   * @param {{ hitEnemy?: boolean }} param0
   *        hitEnemy — true when the current aim raycast hits the AI robot.
   */
  update({ hitEnemy = false } = {}) {
    if (hitEnemy === this.hitEnemy) return;
    this.hitEnemy = hitEnemy;
    const color = hitEnemy ? this.hitColor : this.defaultColor;
    this.dot.style.backgroundColor = color;
    for (const tick of this.ticks) tick.style.backgroundColor = color;
  }

  /**
   * @param {boolean} isFirstPerson — false (third person) hides the crosshair.
   */
  setFirstPerson(isFirstPerson) {
    this.root.style.display = isFirstPerson ? 'block' : 'none';
  }
}

export default Reticle;
