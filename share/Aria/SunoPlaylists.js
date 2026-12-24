return JSON.stringify((function() {
    var seen = {};
    return Array.from(document.querySelectorAll('a[href*="/playlist/"]')).map(function(a) {
        return {title: (a.textContent || '').replace(/\s+/g, ' ').trim(), url: a.href};
    }).filter(function(item) {
        var url = (item.url || '').split('?')[0];
        if (!item.title || !url || seen[url]) return false;
        seen[url] = true;
        item.url = url;
        return true;
    });
})());
