// The Library's adjustable columns: drag the line between two columns (or
// focus it and use the arrow keys) to make one wider; double-click it, or
// press Enter, for the usual width. "Hide systems" gives the games the Systems
// column's room. Remembered in this browser as retromanager.columns, like the
// theme, so a PC and a phone each keep their own. Phones show one column at a
// time, so they get no lines to drag.
// Part of the library page (index.html), which loads these files in order;
// they share one global scope, so each can use what the ones before it define.

const LIBRARY_COLUMNS = (() => {
    const STORE = 'retromanager.columns';
    // The usual widths (as the Library had them before they could be changed), and how far each can go
    const DEFAULTS = { systems: 375, games: 500 };
    const LIMITS = { systems: [180, 640], games: [280, 1600] };
    // Room the game details always keep
    const DETAIL_MIN = 360;
    const clamp = (key, px) => Math.round(Math.min(LIMITS[key][1], Math.max(LIMITS[key][0], px)));
    const current = () => {
        let v = {};
        try { v = JSON.parse(localStorage.getItem(STORE) || '{}') || {}; } catch (e) {}
        const out = { hideSystems: v.hideSystems === true };
        ['systems', 'games'].forEach(k => { if (typeof v[k] === 'number' && isFinite(v[k])) out[k] = clamp(k, v[k]); });
        return out;
    };
    const save = (cols) => {
        try {
            if (cols.systems || cols.games || cols.hideSystems) localStorage.setItem(STORE, JSON.stringify(cols));
            else localStorage.removeItem(STORE);
        } catch (e) {}
    };
    // Change some of them (a width of null is the usual one again). keep=false: only while dragging, not saved yet
    const set = (changes, keep) => {
        const cols = Object.assign(current(), changes);
        ['systems', 'games'].forEach(k => { if (cols[k]) cols[k] = clamp(k, cols[k]); else delete cols[k]; });
        if (keep !== false) save(cols);
        window.dispatchEvent(new CustomEvent('retromanager:columns', { detail: cols }));
        return cols;
    };
    const reset = () => set({ systems: null, games: null, hideSystems: false });
    // Another tab changed them: follow it
    window.addEventListener('storage', (e) => { if (e.key === STORE) window.dispatchEvent(new CustomEvent('retromanager:columns', { detail: current() })); });

    // The widths to draw at, for a page this wide: the saved ones (or the
    // usual ones), made narrower where the window has no room for them, the
    // games column first, so the game details keep DETAIL_MIN
    const fit = (cols, total) => {
        const systems = cols.hideSystems ? 0 : (cols.systems || DEFAULTS.systems);
        let games = cols.games || DEFAULTS.games;
        const gaps = cols.hideSystems ? 1 : 2;
        games = Math.max(LIMITS.games[0], Math.min(games, total - systems - gaps - DETAIL_MIN));
        const sys = cols.hideSystems ? 0 : Math.max(LIMITS.systems[0], Math.min(systems, total - games - gaps - DETAIL_MIN));
        return { systems: sys, games };
    };
    // How wide one may be dragged, with the other as it is
    const maxFor = (key, widths, cols, total) => {
        const gaps = cols.hideSystems ? 1 : 2;
        const other = key === 'systems' ? widths.games : widths.systems;
        return Math.max(LIMITS[key][0], Math.min(LIMITS[key][1], total - other - gaps - DETAIL_MIN));
    };
    return { STORE, DEFAULTS, LIMITS, DETAIL_MIN, current, set, reset, fit, maxFor };
})();

// The settings, kept up to date with every change (from a drag here, Settings, or another tab)
function useLibraryColumns() {
    const [cols, setCols] = React.useState(LIBRARY_COLUMNS.current);
    useEffect(() => {
        const changed = (e) => setCols(e.detail || LIBRARY_COLUMNS.current());
        window.addEventListener('retromanager:columns', changed);
        return () => window.removeEventListener('retromanager:columns', changed);
    }, []);
    return cols;
}

// One line to drag, at `left` pixels in the Library's grid. Its column is
// `column` (systems: the one on its left; games: the one on its left too).
function ColumnHandle({ column, label, left, width, max, onChange }) {
    const min = LIBRARY_COLUMNS.LIMITS[column][0];
    const [dragging, setDragging] = React.useState(false);
    const change = (w, keep) => onChange(w === null ? null : Math.max(min, Math.min(max, Math.round(w))), keep);
    const onPointerDown = (e) => {
        if (e.button !== 0) return;
        e.preventDefault();
        const el = e.currentTarget;
        el.setPointerCapture(e.pointerId);
        setDragging(true);
        document.documentElement.classList.add('col-dragging');
        // The column's left edge stays where it is: the line is its right edge
        const startX = e.clientX, startW = width;
        let last = null;
        const move = (ev) => { last = startW + ev.clientX - startX; change(last, false); };
        const up = () => {
            el.removeEventListener('pointermove', move);
            el.removeEventListener('pointerup', up);
            el.removeEventListener('pointercancel', up);
            setDragging(false);
            document.documentElement.classList.remove('col-dragging');
            if (last !== null) change(last, true);
        };
        el.addEventListener('pointermove', move);
        el.addEventListener('pointerup', up);
        el.addEventListener('pointercancel', up);
    };
    const onKeyDown = (e) => {
        const step = e.shiftKey ? 64 : 16;
        if (e.key === 'ArrowLeft' || e.key === 'ArrowRight') {
            e.preventDefault();
            e.stopPropagation();   // (not the game list's keys)
            change(width + (e.key === 'ArrowRight' ? step : -step), true);
        } else if (e.key === 'Enter') {
            e.preventDefault();
            e.stopPropagation();
            change(null, true);
        }
    };
    return (
        <div className={`col-handle${dragging ? ' dragging' : ''}`} role="separator" aria-orientation="vertical" tabIndex={0}
            aria-label={label} title={`${label} (drag; double-click for the usual width)`} data-col={column}
            aria-valuenow={width} aria-valuemin={min} aria-valuemax={max} aria-valuetext={`${width} pixels wide`}
            style={{ left }} onPointerDown={onPointerDown} onDoubleClick={() => change(null, true)} onKeyDown={onKeyDown} />
    );
}

// The Settings panel's part: this browser's Library columns
function LibraryColumnsSettings() {
    const cols = useLibraryColumns();
    const [note, setNote] = React.useState(null);
    const row = { display: 'flex', gap: 10, alignItems: 'center', flexWrap: 'wrap', fontSize: 13, marginBottom: 8 };
    return (
        <fieldset style={{border: 'none', borderTop: '1px solid var(--border-color)', padding: '12px 0 4px', margin: 0}}>
            <legend style={{fontSize: 14, fontWeight: 700, color: 'var(--accent-pink)', paddingRight: 8}}>Library columns (this browser)</legend>
            <div style={{fontSize: 12, color: 'var(--text-secondary)', marginBottom: 10}}>
                On a computer, drag the line between two Library columns to make one wider, or double-click it to go back to the usual width.
                Remembered in this browser only, like the colours.
            </div>
            <div style={row}>
                <span style={{flex: 1, minWidth: 220}}><b>Systems column</b>
                    <span style={{display: 'block', fontSize: 11, color: 'var(--text-secondary)'}}>Hide it to give the games more room. The Library's Games heading has the same button.</span></span>
                <button className="btn btn-secondary btn-small" aria-pressed={!cols.hideSystems}
                    onClick={() => { setNote(null); LIBRARY_COLUMNS.set({ hideSystems: !cols.hideSystems }); }}>{cols.hideSystems ? 'Show' : 'Hide'}</button>
            </div>
            <div style={row}>
                <span style={{flex: 1, minWidth: 220}}><b>Column widths</b>
                    <span role="status" style={{display: 'block', fontSize: 11, color: 'var(--text-secondary)'}}>{note || 'Put every column back to its usual width and show Systems again.'}</span></span>
                <button className="btn btn-secondary btn-small" onClick={() => { LIBRARY_COLUMNS.reset(); setNote('Columns are back to their usual widths.'); }}>Reset columns</button>
            </div>
        </fieldset>
    );
}
