#ifndef UMBRA_PLAYER_UI_THEME_PRESENTATION_H_
#define UMBRA_PLAYER_UI_THEME_PRESENTATION_H_

namespace umbra::player {
class Player;
}

namespace umbra::theme {
struct Contexts;
class ThemeFeed;
}

namespace umbra::player_ui {

void ShareThemePresentation(umbra::player::Player& player,
                            const umbra::theme::ThemeFeed& feed,
                            const umbra::theme::Contexts& contexts);

}

#endif
