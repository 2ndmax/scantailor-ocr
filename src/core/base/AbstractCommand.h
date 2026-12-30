// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_ABSTRACTCOMMAND_H_
#define SCANTAILOR_CORE_ABSTRACTCOMMAND_H_

#include <memory>
#include <type_traits>
#include <utility>

#include "NonCopyable.h"

template <typename Res, typename... ArgTypes>
class AbstractCommand {
  DECLARE_NON_COPYABLE(AbstractCommand)

 public:
  AbstractCommand() = default;

  using Ptr = std::shared_ptr<AbstractCommand>;

  virtual ~AbstractCommand() = default;

  virtual Res operator()(ArgTypes... args) = 0;
};

template <typename Res, typename Fn, typename... ArgTypes>
class FunctionCommand final : public AbstractCommand<Res, ArgTypes...> {
 public:
  explicit FunctionCommand(Fn fn) : m_fn(std::move(fn)) {}

  Res operator()(ArgTypes... args) override { return m_fn(std::forward<ArgTypes>(args)...); }

 private:
  Fn m_fn;
};

template <typename Res, typename... ArgTypes, typename Fn>
std::shared_ptr<AbstractCommand<Res, ArgTypes...>> makeCommand(Fn&& fn) {
  return std::make_shared<FunctionCommand<Res, std::decay_t<Fn>, ArgTypes...>>(std::forward<Fn>(fn));
}

#endif  // ifndef SCANTAILOR_CORE_ABSTRACTCOMMAND_H_
