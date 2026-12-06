// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_SKINNEDBUTTON_H_
#define SCANTAILOR_CORE_SKINNEDBUTTON_H_

#include <QIcon>
#include <QToolButton>

class QPaintEvent;

/**
 * \brief A button represented by a set of images.
 *
 * The button won't have any borders or effects other than
 * those represented by set of 3 images:
 * \li The normal state image.
 * \li The hover state image.
 * \li The pressed state image.
 */
class SkinnedButton : public QToolButton {
 public:
  /**
   * \brief Construct a skinned button from a single image.
   *
   * \param icon The icon representing the normal state of the button.
   * \param parent An optional parent widget.
   */
  explicit SkinnedButton(const QIcon& icon, QWidget* parent = nullptr);

  /**
   * \brief Construct a skinned button from a set of 3 images.
   *
   * \param normalStateIcon The icon representing the normal state of the button.
   * \param hoverStateIcon The icon representing the hover state of the button.
   * \param pressedStateIcon The icon representing the pressed state of the button.
   * \param parent An optional parent widget.
   *
   * Note that the sizes of all 3 icons should be the same.
   */
  SkinnedButton(const QIcon& normalStateIcon,
                const QIcon& hoverStateIcon,
                const QIcon& pressedStateIcon,
                QWidget* parent = nullptr);

  /**
   * \brief Set the hover state image.
   *
   * \param icon The icon representing the hover state of the button.
   *        It should have the same size as the normal state icon.
   */
  void setHoverImage(const QIcon& icon);

  /**
   * \brief Set the pressed state image.
   *
   * \param icon The icon representing the pressed state of the button.
   *        It should have the same size as the normal state icon.
   */
  void setPressedImage(const QIcon& icon);

  /**
   * \brief Draw the icon with QIcon::Selected when enabled so it matches the selected row text contrast.
   */
  void setUseSelectedIconMode(bool useSelected);

 protected:
  bool event(QEvent* e) override;

  void paintEvent(QPaintEvent* event) override;

 private:
  void initialize();

  void initStyleSheet();

  void updateAppearance();

 private:
  QIcon m_normalStateIcon;
  QIcon m_hoverStateIcon;
  QIcon m_pressedStateIcon;
  bool m_hovered = false;
  bool m_pressed = false;
  bool m_useSelectedIconMode = false;
};


#endif  // ifndef SCANTAILOR_CORE_SKINNEDBUTTON_H_
