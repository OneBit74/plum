# Behaviors

**After this lesson** a template can bring its code along, and you can make events of your own.

## Code with a name

In the last lesson, `makeRow` took an instance and added the handlers. That is fine for the rows,
as they are made in one place. But a template can be used in many places, also inside other templates.
Then you do not want to remember a function call for each instance.

A **behavior** is a function that PLUM calls for you, once for every instance of a template that asks for
it. This is the code of a stepper, a number between two buttons:

<!-- code: stepper-behavior -->
```cpp
struct StepperParts {
  plum::PartRef less{"less"};
  plum::PartRef value{"value"};
  plum::PartRef more{"more"};
};

void addStepper(flecs::entity /*stepper*/, const StepperParts& parts) {
  const plum::State<int> count{0};
  plum::bindText(parts.value, [count] { return std::to_string(count.get()); });
  parts.less->observe<plum::Click>([count](plum::Click&) { count.set(count.get() - 1); });
  parts.more->observe<plum::Click>([count](plum::Click&) { count.set(count.get() + 1); });
}
```
<!-- /code -->

`StepperParts` lists the parts the code needs, by the names that `Part` gave them. The function gets
them already found. It is ordinary code: a state, a binding, two handlers.

And this is the template that asks for it:

<!-- guide-example: steppers -->
```cpp
plum::behavior<StepperParts>(page.world(), "stepper", addStepper);

const flecs::entity stepper = plum::makeTemplate(
    page.world(), "Stepper",
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 10,
                          .align = plum::LayoutAlign::Center},
    plum::Behaviors{.names = {"stepper"}});
plum::makeButton(stepper, "-").set<plum::Part>({"less"});
plum::makeLabel(stepper, "0").set<plum::Part>({"value"});
plum::makeButton(stepper, "+").set<plum::Part>({"more"});

plum::instantiate(page, stepper);
plum::instantiate(page, stepper);
```

<img src="images/steppers.png" width="199" alt="Two steppers from one template, each with a number between minus and plus">
<!-- /guide-example -->

`behavior` registers the function under a name, and the component `Behaviors` in the template mentions
that name. Each instance has a number of its own, because the function ran twice and made two states.

> A `PartRef` stands for an entity and is used like a pointer: `parts.less->observe`. Where an entity is
> needed, as in `bindText`, you can hand it over directly.

The list of parts is an agreement between the template and the code. If somebody renames `more` in the
template, the behavior does not run at all, and PLUM prints which part is missing. That is better than a
button that silently does nothing.

## An event of your own

The bar on top of our app, a field and a button, is a good candidate: it could be used in any
program that collects texts. But its code calls `addTask`, which exists only in ours. How can the bar say
"somebody entered a title" without knowing who listens?

The same way a button does. It emits an **event**. An event is any struct. This goes into `todo.hpp`,
together with a function we need in a moment:

<!-- code: title-entered -->
```cpp
/// Emitted on an AddBar when the user entered a title.
struct TitleEntered {
  std::string title;
};

/// The code behind the templates. Call it before the templates are used.
void registerBehaviors(const flecs::world& world);
```
<!-- /code -->

Here is the behavior, for `todo.cpp`, below the `namespace` without a name:

<!-- code: add-bar-behavior -->
```cpp
// The parts of the template that the code needs, by name.
struct AddBarParts {
  plum::PartRef field{"field"};
  plum::PartRef add{"add"};
};

void registerBehaviors(const flecs::world& world) {
  plum::behavior<AddBarParts>(world, "add-bar", [](flecs::entity bar,
                                                   const AddBarParts& parts) {
    const auto enter = [bar, field = parts.field.entity] {
      const std::string title = field.get<plum::TextField>().text;
      field.ensure<plum::TextField>().text.clear();
      field.modified<plum::TextField>();
      bar.emit<TitleEntered>({title});
    };
    parts.field->observe<plum::TextSubmitted>([enter] { enter(); });
    parts.add->observe<plum::Click>([enter](plum::Click&) { enter(); });
  });
}
```
<!-- /code -->

`enter` takes the text, empties the field and emits the event on the bar. Look at what is not there:
no tasks, no undo. The bar can be tested and reused without them.

> `[bar, field = parts.field.entity]` makes a new variable `field` in the lambda. The entity is
> copied into it, because `parts` is gone when the handler runs.

The bar's template goes to the end of `makeTemplates`:

<!-- code: make-add-bar -->
```cpp
const flecs::entity bar = plum::makeTemplate(world, "AddBar", Row{},
                                             plum::Behaviors{.names = {"add-bar"}});
plum::spawn(bar, plum::TextField{.placeholder = "What needs to be done?"},
            plum::LayoutItem{.width = plum::SizeRule::grow()}, plum::Part{"field"});
const flecs::entity add =
    plum::makeButton(bar, "Add", {.role = plum::ThemeColor::Accent});
add.set<plum::Part>({"add"});
```
<!-- /code -->

## Listening to it

In `buildTodo`, everything that made `top`, `field` and `add`, with `addTyped` and its two
`observe` calls, is replaced by this:

<!-- code: add-bar-use -->
```cpp
const flecs::entity bar =
    plum::instantiate(parent, plum::findTemplate(parent.world(), "AddBar"));
bar.observe<TitleEntered>([tasks, &history](TitleEntered& entered) {
  record(history, "add", tasks, [&] { addTask(tasks, entered.title); });
});
```
<!-- /code -->

The app decides what a new title means here: a task, recorded for undo.

At last, register the behavior in `main()`, right before `makeTemplates`:
`todo::registerBehaviors(world);`

Build it and add a task, once with Enter and once with the button. If nothing happens, read what the
program printed in the terminal. An unknown behavior or a missing part is reported there.

## When to use one

Behaviors suit parts that work on their own: a stepper, a search field, a bar like ours. The code in
`makeRow` needs a task, the list and the history. It could be a behavior too, but it would need a way to
get them. A plain function that takes parameters is simpler. Choose the simpler one.

## Try it

- Some counters should have a reset button and others not, with the same behavior. A `PartRef` can be
  `plum::PartRef::Optional`.
- What does our app do now when somebody enters only spaces? Find the place in the code.

Look and code are apart now. In the [next lesson](18-template-files.md) the look moves out of the C++
code altogether.

## Answers

<details>
<summary>An optional part</summary>

An optional `PartRef` can be tested like a pointer:

<!-- code: reset-behavior -->
```cpp
struct ResetParts {
  plum::PartRef value{"value"};
  plum::PartRef more{"more"};
  plum::PartRef reset{"reset", plum::PartRef::Optional};
};

void addCounter(flecs::entity /*counter*/, const ResetParts& parts) {
  const plum::State<int> count{0};
  plum::bindText(parts.value, [count] { return std::to_string(count.get()); });
  parts.more->observe<plum::Click>([count](plum::Click&) { count.set(count.get() + 1); });
  if (parts.reset) {
    parts.reset->observe<plum::Click>([count](plum::Click&) { count.set(0); });
  }
}
```
<!-- /code -->

The second counter is a variant of the first that adds the button:

<!-- demo: optional-part -->
<img src="images/optional-part.png" width="232" alt="Two counters; only the second has a reset button">
<!-- /demo -->

</details>

<details>
<summary>Only spaces</summary>

The bar emits the event anyway, since it does not know what a good title is. `addTask` refuses it and
returns `false`, the tasks stay the same, and so `record` adds no step. The field is emptied, which it
was not before.

</details>
