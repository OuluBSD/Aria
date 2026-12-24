(function() {
    var button = Array.from(document.querySelectorAll('button')).find(function(element) {
        return (element.textContent || '').trim().toLowerCase() == 'show more';
    });
    if (button) button.click();
    return true;
})()
