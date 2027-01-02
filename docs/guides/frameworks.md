# Use it in React, Vue or Angular

`<lux-player>` is an ordinary HTML element, so it works in any framework. Lux has no package for each one: the small
function below is all they need. It uses `embed` from [the web guide](web.md).

```js
import { embed } from "./embed.mjs";

const engineUrl = new URL("./engine/lux_web_bindings.mjs", import.meta.url).href;

export function startLux(element, source) {
  let stopped = false;
  let player = null;

  const stop = () => {
    if (element.player === player) {
      element.detachPlayer();
    }
    player.dispose();
  };

  embed({ element, source, engineUrl }).then((started) => {
    player = started;
    if (stopped) {
      stop();
    }
  }).catch((error) => console.error("Lux could not start", error));

  return () => {
    stopped = true;
    if (player !== null) {
      stop();
    }
  };
}
```

It starts the player and returns a function that stops it. Call that one when the component goes away, also if the
player is still starting.

## React

```jsx
import { useEffect, useRef } from "react";
import { startLux } from "./start-lux.mjs";

export function Film({ source }) {
  const element = useRef(null);
  useEffect(() => startLux(element.current, source), [source]);
  return <lux-player ref={element} controls="" />;
}
```

## Vue

```vue
<script setup>
import { onBeforeUnmount, onMounted, ref } from "vue";
import { startLux } from "./start-lux.mjs";

const props = defineProps({ source: String });
const element = ref(null);
let stop;

onMounted(() => { stop = startLux(element.value, props.source); });
onBeforeUnmount(() => stop());
</script>

<template><lux-player ref="element" controls /></template>
```

Tell Vue that this is an HTML element and not a component, in the options of its compiler:
`isCustomElement: (tag) => tag === "lux-player"`.

## Angular

```ts
import { Component, CUSTOM_ELEMENTS_SCHEMA, ElementRef, Input, viewChild } from "@angular/core";
import { startLux } from "./start-lux.mjs";

@Component({
  selector: "app-film",
  template: `<lux-player #player controls></lux-player>`,
  schemas: [CUSTOM_ELEMENTS_SCHEMA],
})
export class Film {
  @Input() source = "";
  private player = viewChild.required<ElementRef>("player");
  private stop = () => {};

  ngAfterViewInit() {
    this.stop = startLux(this.player().nativeElement, this.source);
  }

  ngOnDestroy() {
    this.stop();
  }
}
```

The bundler must leave the engine files as they are, because the browser loads them by address. Serve `engine/` and `lux/`
as static files.
