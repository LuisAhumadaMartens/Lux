const labels = { theme: "Theme’s own", always: "Always visible", ambient: "Light from the film", Fill: "Around the film" };

export const optionLabel = value => labels[value] ?? value;
