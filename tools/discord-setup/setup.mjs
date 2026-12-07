// Sets up the Stranded Together Discord server: roles, categories, channels, permissions and the first posts.
// Safe to re-run: everything is matched by name, so nothing is duplicated and existing posts are left alone.
//
//   node tools/discord-setup/setup.mjs          (reads DISCORD_TOKEN and GUILD_ID from tools/discord-setup/.env)
//   node tools/discord-setup/setup.mjs --dry    (prints what it would do, changes nothing)
//
// Needs Node 18+ (built-in fetch). No npm packages.

import { readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const DRY = process.argv.includes('--dry');

// ---- env -------------------------------------------------------------------------------------------------------
const env = {};
try {
  for (const line of readFileSync(join(here, '.env'), 'utf8').split(/\r?\n/)) {
    const m = line.match(/^\s*([A-Z_]+)\s*=\s*(.*?)\s*$/);
    if (m) env[m[1]] = m[2].replace(/^["']|["']$/g, '');
  }
} catch { /* fall through to process.env */ }
const TOKEN = env.DISCORD_TOKEN || process.env.DISCORD_TOKEN;
const GUILD = env.GUILD_ID || process.env.GUILD_ID;
if (!TOKEN || !GUILD) { console.error('Missing DISCORD_TOKEN or GUILD_ID in tools/discord-setup/.env'); process.exit(1); }

// ---- tiny REST client with rate-limit handling ------------------------------------------------------------------
const API = 'https://discord.com/api/v10';
async function api(method, path, body) {
  for (;;) {
    const res = await fetch(API + path, {
      method,
      headers: { Authorization: `Bot ${TOKEN}`, 'Content-Type': 'application/json', 'User-Agent': 'StrandedTogetherSetup (local script, 1.0)' },
      body: body === undefined ? undefined : JSON.stringify(body),
    });
    if (res.status === 429) {
      const j = await res.json().catch(() => ({}));
      await new Promise(r => setTimeout(r, ((j.retry_after ?? 1) + 0.25) * 1000));
      continue;
    }
    if (!res.ok) throw new Error(`${method} ${path} -> ${res.status} ${await res.text()}`);
    return res.status === 204 ? null : res.json();
  }
}
const log = (...a) => console.log(DRY ? '[dry]' : '    ', ...a);

// ---- permission bits --------------------------------------------------------------------------------------------
const P = {
  VIEW: 1n << 10n, SEND: 1n << 11n, REACT: 1n << 6n, HISTORY: 1n << 16n, MANAGE_MSG: 1n << 13n,
  CONNECT: 1n << 20n, SPEAK: 1n << 21n, KICK: 1n << 1n, BAN: 1n << 2n, MODERATE: 1n << 40n,
  MANAGE_THREADS: 1n << 34n, THREADS: 1n << 35n, SEND_IN_THREADS: 1n << 38n, EMBED: 1n << 14n, ATTACH: 1n << 15n,
  MENTION_ALL: 1n << 17n, PRIORITY: 1n << 8n, STREAM: 1n << 9n,
};
const bits = (...f) => f.reduce((a, b) => a | b, 0n).toString();

// ---- layout -----------------------------------------------------------------------------------------------------
const TEAL = 0x3fb6c9;

const ROLES = [
  { name: 'Developer', color: 0x3fb6c9, hoist: true,  mentionable: false, permissions: bits(P.MANAGE_MSG, P.MANAGE_THREADS, P.MENTION_ALL, P.PRIORITY) },
  { name: 'Moderator', color: 0xe0a243, hoist: true,  mentionable: true,  permissions: bits(P.KICK, P.BAN, P.MODERATE, P.MANAGE_MSG, P.MANAGE_THREADS) },
  { name: 'Tester',    color: 0x8a6fd1, hoist: true,  mentionable: true,  permissions: '0' },
  { name: 'Porter',    color: 0x7c8794, hoist: false, mentionable: false, permissions: '0' },
];

// access: 'read' = everyone sees it, only staff post; 'open' = everyone talks; 'staff' = Developer/Moderator only;
//         'testers' = Developer/Moderator/Tester only.
const LAYOUT = [
  { cat: '📌 INFO', channels: [
    { name: '👋┃welcome',       access: 'read', topic: 'Start here: what Stranded Together is and where to find things.' },
    { name: '📜┃rules',         access: 'read', topic: 'Server rules. Short and simple.' },
    { name: '📣┃announcements', access: 'read', topic: 'New releases and news about the mod.' },
    { name: '📥┃downloads',     access: 'read', topic: 'Latest download, install steps and requirements.' },
    { name: '❓┃faq',           access: 'read', topic: 'Answers to the common questions. Read before asking in #setup-help.' },
  ] },
  { cat: '💬 COMMUNITY', channels: [
    { name: '💬┃general',            access: 'open', topic: 'Talk about Stranded Together and DEATH STRANDING.' },
    { name: '📸┃screenshots-and-clips', access: 'open', topic: 'Share your co-op screenshots and clips.' },
    { name: '🤝┃find-a-partner',     access: 'open', topic: 'Looking for someone to play with? Post here: say your time zone and how far you are in the story.' },
    { name: '☕┃off-topic',           access: 'open', topic: 'Anything else.' },
  ] },
  { cat: '🎙 FRAGILE VOICE LINES', channels: [
    { name: '📖┃voice-line-guide',  access: 'read', topic: 'How to suggest a Fragile voice line to replace a Sam line. Read this first.' },
    { name: '🎙┃voice-line-submissions', access: 'open', topic: 'Post your line: one message per line, with the line ID from the sheet and your audio file or a download link.' },
    { name: '📋┃voice-line-status',  access: 'read', topic: 'Which lines are accepted and in the mod, and where the full list is.' },
  ] },
  { cat: '🛠 SUPPORT', channels: [
    { name: '🧰┃setup-help',   access: 'open', topic: 'Install and connection problems. Say your Windows version, game version and what the launcher shows.' },
    { name: '🐞┃bug-reports',  access: 'open', topic: 'Found a bug? One post per bug: what happened, what you expected, steps, and the log files if you have them.' },
    { name: '💡┃suggestions',  access: 'open', topic: 'Ideas for the mod.' },
  ] },
  { cat: '🔊 VOICE', channels: [
    { name: 'Lounge',  type: 2, access: 'open' },
    { name: 'Co-op 1', type: 2, access: 'open', limit: 2 },
    { name: 'Co-op 2', type: 2, access: 'open', limit: 2 },
    { name: 'Co-op 3', type: 2, access: 'open', limit: 2 },
  ] },
  { cat: '🔧 DEVELOPMENT', channels: [
    { name: '🧪┃testing',  access: 'testers', topic: 'Pre-release builds and test coordination.' },
    { name: '🗒┃dev-log',  access: 'staff',   topic: 'Developer notes.' },
    { name: '🤖┃mod-chat', access: 'staff',   topic: 'Moderator chat.' },
  ] },
];

const SHEET_URL = 'https://docs.google.com/spreadsheets/d/1g4KGJfM-P_hvbTmGKk9wVD_0aD52JsORvgne1gHhdaU/edit?usp=sharing';

// ---- first posts (only posted into an empty channel) -------------------------------------------------------------
const embed = (title, description, extra = {}) => ({ title, description, color: TEAL, ...extra });
const POSTS = {
  welcome: [embed('Welcome to Stranded Together',
    'Two-player online co-op for **DEATH STRANDING DIRECTOR\'S CUT**.\n\n' +
    'One of you **hosts** and plays their own save. The other **joins** and plays in the host\'s world: the same story, ' +
    'the same roads, the same cargo and the same enemies. The connection goes through Steam, so there is no port forwarding.\n\n' +
    '**Where to go**\n' +
    '📥 <#downloads> to get the mod\n' +
    '❓ <#faq> for common questions\n' +
    '🧰 <#setup-help> if something does not work\n' +
    '🤝 <#find-a-partner> to find someone to play with\n' +
    '📸 <#screenshots-and-clips> to show off your run\n\n' +
    'Stranded Together is a fan project. It is not affiliated with Kojima Productions, 505 Games or Sony Interactive Entertainment.',
    { footer: { text: 'Stranded Together' } })],
  rules: [embed('Server rules',
    '**1. Be kind.** No harassment, hate or personal attacks.\n' +
    '**2. Keep spoilers marked.** Use spoiler tags (`||text||`) for story spoilers, and say so in the post title.\n' +
    '**3. Use the right channel.** Problems go in <#setup-help> or <#bug-reports>, not <#general>.\n' +
    '**4. No piracy.** The mod needs the Steam version of the game. Do not ask for or share cracked copies.\n' +
    '**5. No advertising or spam.** No invite links or self-promotion without asking a moderator.\n' +
    '**6. Stay safe.** Never share your Steam login. The developer will never ask for your password.\n\n' +
    'Moderators may remove messages and members that break these rules.')],
  downloads: [embed('Download',
    '**Latest version:** [GitHub Releases](https://github.com/TrollTaylor/stranded-together/releases)\n\n' +
    '**Requirements**\n' +
    '• DEATH STRANDING DIRECTOR\'S CUT on **Steam** (not the Epic version), Windows 10 or 11\n' +
    '• Steam running and logged in on both PCs, each with its own account, and the two of you friends on Steam\n' +
    '• The **same Stranded Together version** and the same game version on both PCs\n\n' +
    '**Install**\n' +
    '1. Download `StrandedTogether-<version>.zip` from Releases.\n' +
    '2. In Steam: right-click the game → Manage → Browse local files (the folder with `ds.exe`).\n' +
    '3. Extract **everything** from the zip into that folder.\n' +
    '4. Run **StrandedTogether.exe**. If SmartScreen warns you: More info → Run anyway (the launcher is not signed).')],
  faq: [embed('Frequently asked questions',
    '**Do we both need the game?**\nYes, both players need their own copy of the game on Steam.\n\n' +
    '**Do I need to forward ports?**\nNo. The connection goes through Steam.\n\n' +
    '**Whose save is used?**\nThe host plays their own save and it is the host\'s game that saves the progress. The guest\'s own saves are never opened or changed.\n\n' +
    '**Which character do I play?**\nYou pick Sam or Fragile in her porter suit in the launcher. By default the host is Sam and the guest is Fragile. Cutscenes always show Sam on both screens.\n\n' +
    '**It says the versions do not match.**\nBoth of you must run the same Stranded Together version and the same game version. The launcher updates itself when a new version is out.\n\n' +
    '**SmartScreen blocks the launcher.**\nThe launcher is not signed. Choose More info → Run anyway.\n\n' +
    '**Still stuck?**\nPost in <#setup-help> with your Windows version, game version and what the launcher shows.')],
  'voice-line-guide': [embed('Suggest a Fragile voice line',
    "Players who play **Fragile** hear Sam's voice muted today. You can help change that by recording or suggesting a voice line " +
    "that replaces one of Sam's lines.\n\n" +
    '**How to submit**\n' +
    `1. Open the [voice line sheet](${SHEET_URL}) (also pinned in <#voice-line-status>) and pick a line that has no replacement yet. Note its **line ID**.\n` +
    '2. Post in <#voice-line-submissions>, one message per line, in this format:\n' +
    '```\nLine ID: <id from the sheet>\nSource: own recording / permission / other (say which)\nNotes: tone, anything we should know\n```\n' +
    '3. Attach your audio file, or paste a download link in the same message.\n\n' +
    '**Audio files**\n' +
    '• Uploads: **WAV, MP3 or OGG**, under 10 MB (a Discord limit). For bigger files use a link.\n' +
    '• Links: Google Drive, Dropbox or OneDrive links are fine. Make sure anyone can download them without signing in.\n' +
    '• Record dry: no music, no echo and no background noise. Keep the length close to the original line if the sheet lists it.\n\n' +
    '**Rules for voice lines**\n' +
    '• Send only audio you recorded yourself or have permission to share. No audio ripped from the game, films, shows or other games.\n' +
    "• Say how the audio was made. AI voices are only accepted if you tell us, and never a real person's cloned voice without their consent.\n" +
    '• By posting, you agree the mod may use your line and that you may be credited by your Discord name.\n\n' +
    'A moderator will react with ✅ when a line is accepted, 🔁 when you should redo it, or ❌ when it cannot be used.')],
  'voice-line-status': [embed('Voice line list',
    'The full list of Sam lines, with which ones already have a Fragile replacement, is in the **voice line sheet**.\n' +
    `**[Open the voice line sheet](${SHEET_URL})**\n\n` +
    '✅ accepted · 🔁 needs a redo · ⏳ under review · ⬜ no submission yet')],
  announcements: [embed('Server is open', 'New releases and news will be posted here.')],
};

// ---- run --------------------------------------------------------------------------------------------------------
async function main() {
  const me = await api('GET', '/users/@me');
  console.log(`Logged in as ${me.username}${DRY ? ' (dry run)' : ''}`);
  const guild = await api('GET', `/guilds/${GUILD}`);
  console.log(`Server: ${guild.name}`);

  // roles
  const existingRoles = await api('GET', `/guilds/${GUILD}/roles`);
  const role = {};
  for (const spec of ROLES) {
    let r = existingRoles.find(x => x.name === spec.name);
    if (!r) { log('create role', spec.name); r = DRY ? { id: `dry-${spec.name}` } : await api('POST', `/guilds/${GUILD}/roles`, spec); }
    else { log('update role', spec.name); if (!DRY) await api('PATCH', `/guilds/${GUILD}/roles/${r.id}`, spec); }
    role[spec.name] = r.id;
  }
  const everyone = GUILD; // the @everyone role id equals the guild id

  const deny = (id, d) => ({ id, type: 0, allow: '0', deny: bits(...d) });
  const allow = (id, a) => ({ id, type: 0, allow: bits(...a), deny: '0' });
  const staff = [role.Developer, role.Moderator];

  function overwrites(access, isVoice) {
    const staffAllow = isVoice
      ? [P.VIEW, P.CONNECT, P.SPEAK]
      : [P.VIEW, P.SEND, P.REACT, P.HISTORY, P.EMBED, P.ATTACH];
    const out = [];
    if (access === 'read') {
      out.push(deny(everyone, [P.SEND, P.THREADS, P.SEND_IN_THREADS]));
      for (const s of staff) out.push(allow(s, staffAllow));
    } else if (access === 'staff') {
      out.push(deny(everyone, [P.VIEW]));
      for (const s of staff) out.push(allow(s, staffAllow));
    } else if (access === 'testers') {
      out.push(deny(everyone, [P.VIEW]));
      for (const s of [...staff, role.Tester]) out.push(allow(s, staffAllow));
    }
    return out; // 'open' inherits the defaults
  }

  // channels
  let channels = await api('GET', `/guilds/${GUILD}/channels`);
  const find = (name, type) => channels.find(c => c.name === name && c.type === type);
  const posted = {};
  let pos = 0;

  for (const group of LAYOUT) {
    let cat = find(group.cat, 4) ?? find(group.cat.toLowerCase(), 4);
    const catBody = { name: group.cat, type: 4, position: pos++ };
    if (!cat) { log('create category', group.cat); cat = DRY ? { id: `dry-${group.cat}` } : await api('POST', `/guilds/${GUILD}/channels`, catBody); }
    else { log('update category', group.cat); if (!DRY) await api('PATCH', `/channels/${cat.id}`, { position: catBody.position }); }

    let i = 0;
    for (const spec of group.channels) {
      const type = spec.type ?? 0;
      const body = {
        name: spec.name, type, parent_id: cat.id, position: i++,
        permission_overwrites: overwrites(spec.access, type === 2),
        ...(spec.topic ? { topic: spec.topic } : {}),
        ...(spec.limit ? { user_limit: spec.limit } : {}),
      };
      // find by exact name, or by the plain text after the separator (so re-runs after a rename still match)
      const plain = spec.name.split('┃').pop();
      let ch = channels.find(c => c.type === type && (c.name === spec.name || c.name === plain || c.name.endsWith(`┃${plain}`)));
      if (!ch) { log('create channel', spec.name); ch = DRY ? { id: `dry-${spec.name}` } : await api('POST', `/guilds/${GUILD}/channels`, body); }
      else { log('update channel', spec.name); if (!DRY) await api('PATCH', `/channels/${ch.id}`, body); }
      posted[plain] = ch.id;
    }
  }

  // first posts: <#name> placeholders become real channel mentions; only into channels that have no messages yet
  const mention = s => s.replace(/<#([a-z-]+)>/g, (m, n) => (posted[n] ? `<#${posted[n]}>` : `#${n}`));
  for (const [chan, embeds] of Object.entries(POSTS)) {
    const id = posted[chan];
    if (!id || DRY) { log('post to', chan); continue; }
    const existing = await api('GET', `/channels/${id}/messages?limit=5`);
    const fixed = embeds.map(e => ({ ...e, description: mention(e.description) }));
    if (existing.length) {
      // our own post with the same title: update it in place when the text changed; anything else is left alone
      const mine = existing.find(m => m.author.id === me.id && m.embeds[0]?.title === fixed[0].title);
      if (mine && mine.embeds[0].description !== fixed[0].description) {
        await api('PATCH', `/channels/${id}/messages/${mine.id}`, { embeds: fixed });
        log('updated post in', chan);
      } else log('skip (already has posts)', chan);
      if (mine && chan === 'voice-line-status' && !mine.pinned) await api('PUT', `/channels/${id}/pins/${mine.id}`);
      continue;
    }
    const msg = await api('POST', `/channels/${id}/messages`, { embeds: fixed });
    if (chan === 'voice-line-status') await api('PUT', `/channels/${id}/pins/${msg.id}`);
    log('posted to', chan);
  }

  console.log('\nDone. Manual steps left: server icon and banner, assign the Developer role to yourself, ' +
    'and (optional) enable Community in Server Settings to use rules screening and Announcement channels.');
}

main().catch(e => { console.error(e.message); process.exit(1); });
