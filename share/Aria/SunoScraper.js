return JSON.stringify((function() {
    function clean(value) { return (value || '').replace(/\s+/g, ' ').trim(); }
    var lines = (document.body.innerText || '').split('\n').map(clean);
    var tracks = [], seen = {};
    Array.from(document.querySelectorAll('a[href*="/song/"]')).forEach(function(a) {
        var url = (a.href || '').split('?')[0], title = clean(a.textContent);
        if (!url || !title || seen[url]) return;
        seen[url] = true;
        var i = lines.indexOf(title), genre = '', duration = '', date = '';
        for (var j = i; j >= 0 && j < i + 16; j++) {
            if (lines[j] == '·' && !genre) genre = lines[j + 1] || '';
            if (/^[0-9]+:[0-9]{2}$/.test(lines[j])) duration = lines[j];
            if (/^(Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec) [0-9]{1,2}$/.test(lines[j])) date = lines[j];
        }
        tracks.push({title: title, url: url, date: date, duration: duration, genre: genre});
    });
    var styles = lines.indexOf('Styles'), genre = styles >= 0 ? lines[styles + 1] || '' : '';
    var lyricStart = -1;
    for (var i = Math.max(styles, 0); i < lines.length; i++)
        if (lines[i].indexOf('[Verse ') == 0) { lyricStart = i; break; }
    var lyric = [];
    for (var i = lyricStart; i >= 0 && i < lines.length; i++) {
        if (i > lyricStart && (/^([0-9]+mo|[0-9]+w|[0-9]+d),/.test(lines[i]) ||
            /^[0-9]+:[0-9]{2}$/.test(lines[i]) || lines[i] == '--:--')) break;
        lyric.push(lines[i]);
    }
    var selectedTitle = styles >= 3 ? lines[styles - 3] : '';
    var selected = tracks.find(function(t) { return t.title == selectedTitle; });
    return {valid_page: true, playlist: {title: document.title, url: location.href, tracks: tracks},
        selected: {title: selectedTitle, url: selected ? selected.url : '',
        genre: genre, lyrics: lyric.join('\n'), raw: ''}};
})());
