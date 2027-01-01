/* SPDX-License-Identifier: GPL-3.0-or-later. Part of EZ2PORT. See ../../../../LICENSE. */
'use strict';
const WORDS = {
  en: {
    card: 'Card', live: 'Live', songs: 'Songs', players: 'Players', link: 'Connection',
    h_card: 'Player card', h_live: 'Now playing', h_songs: 'Select a music', h_players: 'Players', h_link: 'Connection',
    ready: 'Hold the back of the phone against the reader.\nThe screen must be on. This app does not have to be open.',
    off: 'NFC is off. Tap here to turn it on.', none: 'This phone cannot act as a card.', read: 'Read by the card reader.',
    note: 'Your name, PIN and scores are on the game, not in this phone.',
    unknown: 'The game does not know this card yet. Tap it on a reader, or add it to your profile there with CARDS.',
    save: 'Export', bring: 'Import', offline: 'Offline', connected: 'Connected',
    searching: 'Looking for the game…', lost: 'The game was not found.\nJoin the same Wi-Fi as the cabinet, and check that the game is running.',
    vpn: 'This phone is using a VPN, which can keep it from finding the game.\nTurn it off, or let EZ2PORT Card go around it in the VPN’s settings.',
    address: 'Address of the game', example: 'such as 192.168.1.20', connect: 'Connect', again: 'Search again',
    auto: 'The app finds the game by itself. If it does not, type the address here: the game writes it in ez2play.log.',
    idle: 'Nobody is playing.', choosing: 'Choosing a song', guest: 'Player %s', last: 'Last played', combo: 'combo', level: 'Lv. %s',
    failed: 'Failed', all: 'All combo', now: 'now', min: '%s min ago', hour: '%s h ago',
    find: 'Title or artist', every: 'All', played: 'Played', notcleared: 'Not cleared', new: 'Not played', nosongs: 'No song matches.',
    count: '%s songs', machine: 'Machine best', best: 'Player bests', noscore: 'No score yet.',
    noplayers: 'No player has a card on this game yet.', norank: 'No rank yet', stages: '%s songs played', topoints: '%s to the next colour', top: 'Top colour',
    rivals: 'Rivals', classic: 'Classic', bms: 'BMS', recent: 'Played last', plays: 'All scores', noplays: 'No score in this mode yet.',
    you: 'You', rival: 'Rival', versus: 'Against you: %a ahead, %b behind', more: 'Show all',
    loading: 'Loading…',
  },
  fr: {
    card: 'Carte', live: 'En direct', songs: 'Morceaux', players: 'Joueurs', link: 'Connexion',
    h_card: 'Carte joueur', h_live: 'En ce moment', h_songs: 'Choix du morceau', h_players: 'Joueurs', h_link: 'Connexion',
    ready: 'Posez le dos du téléphone contre le lecteur.\nL’écran doit être allumé. L’application n’a pas besoin d’être ouverte.',
    off: 'Le NFC est désactivé. Touchez ici pour l’activer.', none: 'Ce téléphone ne peut pas servir de carte.', read: 'Carte lue par le lecteur.',
    note: 'Votre nom, votre code et vos scores sont dans le jeu, pas dans ce téléphone.',
    unknown: 'Le jeu ne connaît pas encore cette carte. Posez-la sur un lecteur, ou ajoutez-la à votre profil avec CARDS.',
    save: 'Exporter', bring: 'Importer', offline: 'Hors ligne', connected: 'Connecté',
    searching: 'Recherche du jeu…', lost: 'Le jeu est introuvable.\nConnectez-vous au même Wi-Fi que la borne et vérifiez que le jeu est lancé.',
    vpn: 'Ce téléphone utilise un VPN, qui peut l’empêcher de trouver le jeu.\nDésactivez-le, ou excluez EZ2PORT Card dans les réglages du VPN.',
    address: 'Adresse du jeu', example: 'par exemple 192.168.1.20', connect: 'Se connecter', again: 'Chercher à nouveau',
    auto: 'L’application trouve le jeu toute seule. Sinon, tapez son adresse ici : le jeu l’écrit dans ez2play.log.',
    idle: 'Personne ne joue.', choosing: 'Choix d’un morceau', guest: 'Joueur %s', last: 'Derniers morceaux joués', combo: 'combo', level: 'Niv. %s',
    failed: 'Échec', all: 'All combo', now: 'à l’instant', min: 'il y a %s min', hour: 'il y a %s h',
    find: 'Titre ou artiste', every: 'Tous', played: 'Joués', notcleared: 'Non réussis', new: 'Jamais joués', nosongs: 'Aucun morceau ne correspond.',
    count: '%s morceaux', machine: 'Records de la borne', best: 'Records des joueurs', noscore: 'Aucun score pour l’instant.',
    noplayers: 'Aucun joueur n’a encore de carte sur ce jeu.', norank: 'Pas encore de rang', stages: '%s morceaux joués', topoints: '%s avant la couleur suivante', top: 'Dernière couleur',
    rivals: 'Rivaux', classic: 'Classic', bms: 'BMS', recent: 'Joués récemment', plays: 'Tous les scores', noplays: 'Aucun score dans ce mode pour l’instant.',
    you: 'Vous', rival: 'Rival', versus: 'Face à vous : %a devant, %b derrière', more: 'Tout afficher',
    loading: 'Chargement…',
  },
};
const LANG = /^fr/i.test(navigator.language) ? 'fr' : 'en';
document.documentElement.lang = LANG;
const W = (k, a) => (WORDS[LANG][k] || k).replace('%s', a);
