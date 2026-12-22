// The first-run setup page (setup.html), five steps: how you play (and your retroarch.cfg), where the
// games are, game services, who plays, and an overview. Everything past the first is optional.
// Plain JavaScript, loaded where its <script> tag is in the page.
// Finishing notes that setup has been done (backend/routes/setup.py), so it isn't shown again.
const $ = (id) => document.getElementById(id);
const el = (tag, props, ...children) => { const node = Object.assign(document.createElement(tag), props || {}); children.forEach(c => node.append(c)); return node; };
const ORDER = ['setup', 'games', 'services', 'people', 'overview'];
let state = null;                 // /api/setup
let cfgSource = null;             // what the save settings were read from, if anything
let people = [];                  // [{name, role}] still to be made
let shared = 0;                   // saves nobody's in particular
const done = { services: [], people: '', login: false };
const jsonCall = async (url, method, body) => {
    const d = await (await fetch(url, { method, headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) })).json();
    if (!d.success) throw new Error(d.error || 'that didn’t work');
    return d;
};

const show = (step) => {
    ORDER.forEach(name => { $(name).hidden = name !== step; });
    document.querySelectorAll('ol.steps li').forEach(li => {
        li.classList.toggle('on', li.dataset.step === step);
        li.classList.toggle('past', ORDER.indexOf(li.dataset.step) < ORDER.indexOf(step));
    });
    if (step === 'overview') overview();
    window.scrollTo(0, 0);
};
document.querySelectorAll('[data-go]').forEach(button => button.addEventListener('click', () => show(button.dataset.go)));
document.querySelectorAll('ol.steps li').forEach(li => li.addEventListener('click', () => show(li.dataset.step)));

// ---------------------------------------------------------------- 1 · Setup
const mode = () => document.querySelector('input[name="mode"]:checked').value;
document.querySelectorAll('input[name="mode"]').forEach(input => input.addEventListener('change', () => { $('retroarch').hidden = mode() !== 'retroarch'; }));
const savePick = () => (document.querySelector('input[name="save-location"]:checked') || {}).value;
const setSaves = (location, sorting, stateSorting) => {
    document.querySelectorAll('input[name="save-location"]').forEach(input => { input.checked = input.value === location; });
    $('save-sorting').value = sorting;
    $('state-sorting').value = stateSorting;
};
document.querySelectorAll('#saves-box input, #saves-box select').forEach(control => control.addEventListener('change', () => {
    $('saves-tag').textContent = cfgSource ? `from ${cfgSource}, then changed` : 'set by hand';
}));

const look = async () => {
    $('library-summary').textContent = 'Looking at the folders…';
    try {
        state = await (await fetch('/api/setup')).json();
    } catch (e) {
        $('library-summary').textContent = `Couldn't reach RetroManager: ${e.message}`;
        return;
    }
    const { library, folders, saves } = state;
    const games = (n) => `${n} game${n === 1 ? '' : 's'}`;
    $('library-summary').textContent = library.games
        ? `Found ${games(library.games)} in ${library.systems} system folder${library.systems === 1 ? '' : 's'}.`
        : 'There are no games here yet, which is as it should be for a new library: you can add them in a moment.';
    $('games-path').value = state.on_host || 'RetroGames/roms';
    $('systems-tag').textContent = library.list.length ? `${library.list.filter(s => s.gamelist).length} of ${library.list.length} have a gamelist` : '';
    $('system-list').replaceChildren(...library.list.map(s => el('tr', null,
        el('td', null, el('code', { textContent: s.name })), el('td', { textContent: s.gamelist ? 'gamelist found' : 'no gamelist' }),
        el('td', { className: `state ${s.gamelist ? 'ok' : 'warn'}`, textContent: games(s.games) }))));
    const list = $('folder-list');
    list.replaceChildren();
    folders.forEach(folder => {
        const good = folder.exists && (folder.writable || !folder.written);
        list.append(el('tr', null,
            el('td', null, el('b', { textContent: folder.label }), el('div', { className: 'quiet', textContent: folder.holds })),
            el('td', { className: `state ${good ? 'ok' : 'not'}`, textContent: !folder.exists ? 'Not there' : good ? 'Ready' : "Can't be written to" })));
    });
    const where = state.on_host || 'RetroGames';
    $('where').replaceChildren('The library is in ', el('code', { textContent: where }), where.startsWith('.') ? ' beside docker-compose.yml' : '',
        '. To use folders you already have somewhere else, see "Paths" in docs/setup.md: it is one line in a file.');
    const bad = folders.filter(f => !f.exists || (f.written && !f.writable));
    $('folder-problem').hidden = !bad.length;
    if (bad.length) {
        $('folder-problem').textContent = `${bad.map(f => f.label).join(', ')}: ${bad.length === 1 ? "this folder isn't" : "these folders aren't"} usable yet. `
            + 'Make sure the folder exists and that the user Docker runs as may write to it, then reload this page. You can go on without, but what needs that folder will fail.';
    }
    // Where saves are kept: as set, else as the files found suggest
    const { location, beside_roms: beside, in_folders: separate } = saves;
    const many = (n) => (n >= 500 ? 'over 500' : String(n));
    const suggested = beside > separate ? 'roms' : 'folders';
    $('saves-found').textContent = beside || separate
        ? `Found ${many(separate)} save file${separate === 1 ? '' : 's'} in the saves folders and ${many(beside)} beside the games, so ${suggested === 'roms' ? 'beside the games' : 'folders of their own'} looks right.`
        : 'No saves yet. If you’re not sure, choose the first: it’s what RetroArch does unless told otherwise.';
    setSaves(beside || separate ? (location === 'roms' || suggested === 'roms' ? 'roms' : 'folders') : location, saves.sorting, saves.state_sorting);
};

// Reading the choices off a retroarch.cfg: chosen on this device, found in RetroArch's folder (if it's
// mounted) or pasted. The save settings below fill in to match; they're kept when Next is pressed.
const askCfg = (body) => jsonCall('/api/setup/retroarch-cfg', 'POST', body);
let reading = null;
const readCfg = async (body, source) => {
    reading = body;
    $('cfg-result').hidden = false;
    $('cfg-source').textContent = source;
    $('cfg-notes').replaceChildren();
    try {
        const d = await askCfg(body);
        if (reading !== body) return;   // another was chosen meanwhile
        $('cfg-notes').replaceChildren(...d.notes.map(n => el('li', { textContent: n })));
        if (d.found) {
            setSaves(d.save_location, d.save_sorting, d.state_sorting);
            cfgSource = 'retroarch.cfg';
            $('saves-tag').textContent = 'from retroarch.cfg';
            $('saves-box').open = true;
        }
    } catch (e) {
        if (reading === body) $('cfg-notes').replaceChildren(el('li', { textContent: `Couldn't read it: ${e.message}` }));
    }
};
// Only the lines about saves leave this device: the file can hold passwords (RetroAchievements')
const aboutSaves = (text) => text.split(/\r?\n/).filter(line => /savefile|savestate|system_directory/.test(line)).join('\n');
$('cfg-read').addEventListener('click', () => readCfg({ text: aboutSaves($('cfg-text').value) }, 'What you pasted says:'));
const chooseFile = async (file) => {
    if (!file) return;
    if (file.size > 5e6) {   // (a real one is well under 1 MB)
        reading = null;
        $('cfg-result').hidden = false;
        $('cfg-source').textContent = `${file.name}:`;
        $('cfg-notes').replaceChildren(el('li', { textContent: "That's too big to be a retroarch.cfg." }));
        return;
    }
    readCfg({ text: aboutSaves(await file.text()) }, `${file.name} says:`);
};
$('cfg-upload').addEventListener('change', () => chooseFile($('cfg-upload').files[0]));
const drop = $('cfg-drop');
['dragover', 'drop'].forEach(type => drop.addEventListener(type, (e) => {
    e.preventDefault();
    if (type === 'drop') chooseFile(e.dataTransfer.files[0]);
}));
const readFound = () => readCfg({ file: $('cfg-files').value }, `${$('cfg-files').value} says:`);
$('cfg-files').addEventListener('change', readFound);
document.querySelectorAll('[data-cfg]').forEach(button => button.addEventListener('click', () => {
    const way = button.dataset.cfg;
    $('cfg-found').hidden = way !== 'found';
    $('cfg-paste').hidden = way !== 'paste';
    if (way === 'found') readFound();
    if (way === 'manual') { reading = null; cfgSource = null; $('cfg-result').hidden = true; $('saves-tag').textContent = 'set by hand'; $('saves-box').open = true; }
}));
const findCfg = async () => {
    try {
        const d = await (await fetch('/api/setup/retroarch-cfg')).json();
        if (!d.success) return;
        $('cfg-found-link').hidden = !d.files.length;
        $('cfg-none').hidden = !!d.files.length;
        $('cfg-files').replaceChildren(...d.files.map(f => el('option', { value: f, textContent: f })));
        if (d.files.length) { $('cfg-found').hidden = false; readFound(); }
    } catch (e) { /* choosing or pasting one is still there */ }
};
$('setup-next').addEventListener('click', async () => {
    $('setup-message').textContent = '';
    const picked = savePick(), sorting = $('save-sorting').value, stateSorting = $('state-sorting').value;
    if (mode() === 'retroarch' && picked && state && (picked !== state.saves.location || sorting !== state.saves.sorting || stateSorting !== state.saves.state_sorting)) {
        try {
            await jsonCall('/api/settings', 'PUT', { values: { save_location: picked, save_sorting: sorting, state_sorting: stateSorting } });
            Object.assign(state.saves, { location: picked, sorting, state_sorting: stateSorting });
        } catch (e) {
            $('setup-message').textContent = `Couldn't save where saves are kept: ${e.message}`;
            return;
        }
    }
    show('games');
});

// ---------------------------------------------------------------- 2 · Games: a look inside the library's folders
let looking = '';
const browse = async (path) => {
    const d = await (await fetch(`/api/setup/browse?root=roms&path=${encodeURIComponent(path)}`)).json();
    if (!d.success) { $('tree').replaceChildren(el('p', { className: 'quiet', textContent: d.error || 'Couldn’t look inside.' })); return; }
    looking = d.path;
    $('browser-title').textContent = d.path ? `Inside ${d.path}` : 'Inside the games folder';
    $('browser-up').hidden = d.parent === null;
    $('browser-up').onclick = () => browse(d.parent);
    $('tree').replaceChildren(...(d.folders.length ? d.folders.map(f => {
        const row = el('div', { className: 'row', tabIndex: 0, role: 'button' }, `📁 ${f.name}`, el('small', { textContent: f.games ? `${f.games} game${f.games === 1 ? '' : 's'}` : (f.folders ? 'folders inside' : 'empty') }));
        const open = () => { if (f.folders || !f.games) browse(f.path); };
        row.addEventListener('click', open);
        row.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); open(); } });
        return row;
    }) : [el('p', { className: 'quiet', textContent: 'No folders in here.' })]));
};
$('browse-roms').addEventListener('click', () => { $('browser').hidden = false; browse(''); });
$('browser-close').addEventListener('click', () => { $('browser').hidden = true; });

// ---------------------------------------------------------------- 3 · Services
const filled = (form) => Object.fromEntries([...new FormData(form)].map(([key, value]) => [key, String(value).trim()]).filter(([, value]) => value));
const saveServices = async () => {
    const message = $('services-message');
    message.textContent = '';
    const ss = filled($('ss-form')), ra = filled($('ra-form'));
    if (Object.keys(ss).length && !(ss.screenscraper_login && ss.screenscraper_password)) {
        $('ss-box').open = true;
        message.textContent = 'ScreenScraper needs the developer ID and password. Fill them in, or clear that box.';
        return false;
    }
    if (Object.keys(ra).length && !(ra.retroachievements_user && ra.retroachievements_api_key)) {
        $('ra-box').open = true;
        message.textContent = 'RetroAchievements needs both the user name and the Web API key.';
        return false;
    }
    const values = { ...ss, ...ra };
    done.services = [Object.keys(ss).length && 'ScreenScraper', Object.keys(ra).length && 'RetroAchievements'].filter(Boolean);
    if (!Object.keys(values).length) return true;
    try {
        await jsonCall('/api/settings', 'PUT', { values });
        return true;
    } catch (e) {
        message.textContent = `Couldn't save them: ${e.message}`;
        return false;
    }
};
$('services-next').addEventListener('click', async () => { if (await saveServices()) toPeople(); });
$('services-skip').addEventListener('click', () => { done.services = []; $('ss-form').reset(); $('ra-form').reset(); toPeople(); });

// ---------------------------------------------------------------- 4 · People
const toPeople = async () => {
    try {
        const d = await (await fetch('/api/accounts/shared-saves')).json();
        shared = d.success && !d.beside_roms ? d.saves + d.states : 0;
    } catch (e) { shared = 0; }
    $('beside-note').hidden = !(state && (savePick() === 'roms' || (state.saves.location === 'roms' && mode() !== 'retroarch')));
    paintPeople();
    show('people');
};
$('multi').addEventListener('change', () => { $('multi-box').hidden = !$('multi').checked; });
$('login').addEventListener('change', () => { $('pin-form').hidden = !$('login').checked; paintPeople(); });
const paintPeople = () => {
    $('people-list').replaceChildren(...people.map((p, i) => {
        const role = el('select', { ariaLabel: `${p.name}'s role` }, el('option', { textContent: 'admin' }), el('option', { textContent: 'player' }));
        role.value = p.role;
        role.addEventListener('change', () => { p.role = role.value; paintPeople(); });
        return el('div', { className: 'person' }, el('span', { className: 'name', textContent: `👤 ${p.name}` }), role,
            el('button', { type: 'button', textContent: '✕', ariaLabel: `Remove ${p.name}`, onclick: () => { people.splice(i, 1); paintPeople(); } }));
    }));
    $('take-label').hidden = !(shared && people.length);
    const admins = people.filter(p => p.role === 'admin');
    $('admin-name').replaceChildren(...admins.map(p => el('option', { textContent: p.name })));
};
$('add-person').addEventListener('click', () => {
    const name = $('new-name').value.trim();
    $('people-message').textContent = '';
    if (!name) return;
    if (people.some(p => p.name.toLowerCase() === name.toLowerCase())) { $('people-message').textContent = `${name} is already added.`; return; }
    people.push({ name, role: people.length ? 'player' : 'admin' });
    $('new-name').value = '';
    paintPeople();
});
$('new-name').addEventListener('keydown', (e) => { if (e.key === 'Enter') { e.preventDefault(); $('add-person').click(); } });
$('people-skip').addEventListener('click', () => { $('multi').checked = false; $('multi-box').hidden = true; people = []; done.people = ''; show('overview'); });
$('people-next').addEventListener('click', async () => {
    const message = $('people-message');
    message.textContent = '';
    if (!$('multi').checked || !people.length) { done.people = ''; show('overview'); return; }
    const login = $('login').checked;
    const form = Object.fromEntries(new FormData($('pin-form')));
    const admin = $('admin-name').value, pin = String(form.pin || '');
    if (login) {
        if (!admin) { message.textContent = 'Login needs an admin: make one of the people an admin.'; return; }
        if (!/^\d{4,8}$/.test(pin)) { message.textContent = 'A PIN is 4 to 8 digits.'; return; }
        if (pin !== String(form.again || '')) { message.textContent = 'The two PINs aren’t the same.'; return; }
    }
    $('people-next').disabled = true;
    try {
        for (const [i, p] of people.entries()) {
            if (p.made) continue;
            await jsonCall('/api/accounts/people', 'POST', { name: p.name, take_shared: i === 0 && !!shared && $('take').checked });
            p.made = true;
        }
        for (const p of people) if (p.role === 'admin' && !p.roled) { await jsonCall('/api/accounts/profile', 'PUT', { name: p.name, role: 'admin' }); p.roled = true; }
        if (login) {
            await jsonCall('/api/accounts/profile', 'PUT', { name: admin, role: 'admin', pin });
            await jsonCall('/api/accounts/enabled', 'PUT', { enabled: true, profile: admin, pin });
        }
        done.people = people.map(p => `${p.name} (${p.role})`).join(', ');
        done.login = login ? admin : '';
        show('overview');
    } catch (e) {
        message.textContent = `Couldn't set that up: ${e.message}`;
    }
    $('people-next').disabled = false;
});

// ---------------------------------------------------------------- 5 · Overview
const finish = async () => {
    try { await fetch('/api/setup/done', { method: 'POST' }); } catch (e) {}
};
const overview = () => {
    const { library, saves } = state || { library: { games: 0, systems: 0, list: [] }, saves: {} };
    const rows = [];
    const row = (what, text, ok = true, tag) => rows.push(el('tr', null, el('td', { textContent: what }), el('td', { textContent: text }),
        el('td', { className: `state ${ok ? 'ok' : 'warn'}`, textContent: tag || (ok ? '✓ Ready' : 'Optional') })));
    row('Games', library.games ? `${library.games} game${library.games === 1 ? '' : 's'} in ${library.systems} system${library.systems === 1 ? '' : 's'} (${library.list.filter(s => s.gamelist).length} with a gamelist)` : 'None yet: add some after this', !!library.games, library.games ? '✓ Ready' : 'Add some');
    const kept = (loc, sorting) => `${loc === 'roms' ? 'beside the games' : 'in folders of their own'}${sorting && loc !== 'roms' ? `, sorted by ${{ system: 'system', core: 'emulator', content: 'game folder', content_core: 'game folder and emulator', none: 'nothing' }[sorting] || sorting}` : ''}`;
    row('Saves', mode() === 'folder' ? 'Left as they were' : `Kept ${kept(saves.location, saves.sorting)}`);
    row('RetroArch settings', mode() === 'folder' ? 'Not using RetroArch' : cfgSource ? `Read from ${cfgSource}${$('saves-tag').textContent.endsWith('changed') ? ', then changed' : ''}` : 'Set by hand');
    row('Game services', done.services.length ? `${done.services.join(' and ')} saved` : 'None yet: pictures still come from libretro thumbnails', !!done.services.length, done.services.length ? '✓ Saved' : 'Optional');
    row('People', done.people ? `${done.people}${done.login ? `. Login is on, and this device is signed in as ${done.login}` : '. Login is off'}` : 'Everyone shares one set of saves; anyone on your network can edit', !!done.people, done.people ? '✓ Set' : 'Optional');
    $('summary').replaceChildren(...rows);
    finish();
};
$('finish').addEventListener('click', () => { window.location.replace('/'); });

show('setup');
look().then(findCfg);
