// Draws the PNG and ICO icons from docs/favicon.svg. Run after changing it: node site/icons.js
const fs = require('fs'), path = require('path'), { chromium } = require('playwright');
const docs = path.join(__dirname, '..', 'docs');
const svg = fs.readFileSync(path.join(docs, 'favicon.svg'), 'utf8').trim();
const flat = svg.replace(' rx="14"', '');  // phones round the corners themselves
const mask = flat.replace('<path', '<g transform="translate(6.4 6.4) scale(.8)"><path').replace('</svg>', '</g></svg>');

(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const png = async (src, size) => {
    await page.setViewportSize({ width: size, height: size });
    await page.setContent(`<style>body{margin:0}svg{display:block;width:${size}px;height:${size}px}</style>${src}`);
    return page.screenshot({ omitBackground: true });
  };
  const save = (name, data) => fs.writeFileSync(path.join(docs, name), data);
  for (const s of [48, 96, 120, 192, 512]) save(`icons/icon-${s}.png`, await png(svg, s));
  save('icons/maskable-512.png', await png(mask, 512));
  save('apple-touch-icon.png', await png(flat, 180));

  // favicon.ico: 16, 32 and 48 px PNG images in one file
  const sizes = [16, 32, 48], images = [];
  for (const s of sizes) images.push(await png(svg, s));
  const head = Buffer.alloc(6 + 16 * sizes.length);
  head.writeUInt16LE(1, 2); head.writeUInt16LE(sizes.length, 4);
  let offset = head.length;
  sizes.forEach((s, i) => {
    const e = 6 + 16 * i;
    head[e] = head[e + 1] = s;
    head.writeUInt16LE(1, e + 4); head.writeUInt16LE(32, e + 6);
    head.writeUInt32LE(images[i].length, e + 8); head.writeUInt32LE(offset, e + 12);
    offset += images[i].length;
  });
  save('favicon.ico', Buffer.concat([head, ...images]));
  await browser.close();
})();
