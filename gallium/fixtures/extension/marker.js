const marker = document.createElement('p');
marker.textContent = `Gallium extension: ${chrome.runtime.id}`;
document.body.append(marker);
